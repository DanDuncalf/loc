#!/usr/bin/env python3
"""
LOC Build & Installation System
================================
Unified Python build orchestrator for LOC (Live Codebase Access Layer).

Supports both Windows (MSVC) and WSL/Linux (GCC/Clang) builds,
runs the full test suite, packages MCP server artifacts, and
offers targeted install/uninstall commands.

Usage:
    python build_system.py [command] [options]

Commands:
    build       Build LOC binaries (loc.exe/loc, loc_service).
    test        Build (if needed) and run all test phases.
    package     Build + test + package release artifacts with MCP servers.
    install     Package and install to a target directory.
    clean       Remove build artifacts.
    uninstall   Remove installed files.
    all         Full cycle: clean -> build -> test -> package (default).

Options:
    --wsl           Build for WSL/Linux (default: detect automatically).
    --windows       Force Windows build (default: detect automatically).
    --prefix DIR    Install prefix (default: ~/Tools/loc or /usr/local).
    --destdir DIR   Staging root for install.
    --mcp-only      Only build/install the MCP server components.
    --skip-mcp      Skip MCP server packaging.
    --skip-tests    Skip test execution.
    --debug         Build with debug flags (no optimization, debug symbols).
    --tsan          Build with ThreadSanitizer (WSL/Linux only).
    --json          Output results as JSON (for programmatic consumption).
    --verbose, -v   Verbose output.
    --help, -h      Show this help message.

Examples:
    python build_system.py build
    python build_system.py build --wsl
    python build_system.py test
    python build_system.py package --prefix ~/.local
    python build_system.py install --prefix %USERPROFILE%\\Tools\\bin
"""

import argparse
import json
import os
import pathlib
import platform
import shutil
import subprocess
import sys
import tempfile
import time


# ---------------------------------------------------------------------------
# Constants
# ---------------------------------------------------------------------------

PROJECT_ROOT = pathlib.Path(__file__).parent.resolve()
SRC_DIR = PROJECT_ROOT / "src"
TEST_DIR = PROJECT_ROOT / "tests"
SHARED_DIR = PROJECT_ROOT.parent / "shared"
MCP_DIR = PROJECT_ROOT / "mcp"
MCP_PYTHON_DIR = MCP_DIR / "loc_mcp_python"
MCP_NODE_DIR = MCP_DIR / "loc_mcp_node"

# Windows default install prefix
WINDOWS_DEFAULT_PREFIX = pathlib.Path(os.environ.get("USERPROFILE", "C:/Users/Default")) / "Tools" / "loc"

# WSL/Linux default install prefix
LINUX_DEFAULT_PREFIX = pathlib.Path("/usr/local/bin")

BUILD_DIR = PROJECT_ROOT / "build"
PACKAGE_DIR = PROJECT_ROOT / "dist"
MCP_COPY_IGNORE = shutil.ignore_patterns(
    "__pycache__",
    "*.pyc",
    "*.pyo",
    ".git",
    "node_modules",
    "dist",
    "build",
)


# ---------------------------------------------------------------------------
# Platform detection
# ---------------------------------------------------------------------------

def is_wsl() -> bool:
    """Detect if running inside WSL."""
    try:
        with open("/proc/version", "r") as f:
            version_text = f.read().lower()
            return "microsoft" in version_text or "wsl" in version_text
    except (FileNotFoundError, OSError):
        return False


def is_windows() -> bool:
    """Detect if running on native Windows."""
    return platform.system() == "Windows"


def detect_platform() -> str:
    """Return 'windows', 'wsl', or 'linux'."""
    if is_windows():
        return "windows"
    if is_wsl():
        return "wsl"
    return "linux"


def make_path_native(path: pathlib.Path) -> str:
    """Convert a path to native format for the current platform."""
    p = str(path.resolve())
    if detect_platform() == "wsl" and p[1:3] == ":\\":
        # Convert Windows path to WSL path: E:\llama\loc -> /mnt/e/llama/loc
        drive = p[0].lower()
        rest = p[3:].replace("\\", "/")
        return f"/mnt/{drive}/{rest}"
    return p


# ---------------------------------------------------------------------------
# Utility
# ---------------------------------------------------------------------------

def _resolve_executable(cmd):
    """Resolve a command to its full path, handling .cmd/.bat on Windows."""
    if isinstance(cmd, str):
        return cmd
    if not cmd:
        return cmd
    exe = cmd[0]
    resolved = shutil.which(exe)
    if resolved:
        cmd[0] = resolved
    return cmd


def run_command(cmd, cwd=None, timeout=600, verbose=False, env=None) -> subprocess.CompletedProcess:
    """Run a command and return the CompletedProcess result."""
    cmd = _resolve_executable(cmd if isinstance(cmd, list) else list(cmd.split()) if isinstance(cmd, str) else list(cmd))
    if verbose:
        print(f"[CMD] {' '.join(str(c) for c in cmd)}")
    try:
        result = subprocess.run(
            cmd,
            cwd=cwd or str(PROJECT_ROOT),
            capture_output=True,
            text=True,
            timeout=timeout,
            env=env or os.environ.copy(),
        )
        if verbose:
            if result.stdout:
                print(result.stdout)
            if result.stderr:
                print(result.stderr, file=sys.stderr)
        return result
    except subprocess.TimeoutExpired:
        print(f"ERROR: Command timed out after {timeout}s: {' '.join(str(c) for c in cmd)}")
        return subprocess.CompletedProcess(cmd, -1, "", "Timeout")
    except FileNotFoundError as e:
        print(f"ERROR: Required executable not found: {e}")
        return subprocess.CompletedProcess(cmd, -1, "", str(e))


def check_tool(name: str) -> bool:
    """Check if a tool is available on PATH."""
    return shutil.which(name) is not None


def confirm(prompt: str) -> bool:
    """Ask for user confirmation."""
    response = input(f"{prompt} [y/N] ").strip().lower()
    return response in ("y", "yes")


def apply_destdir(prefix: pathlib.Path, destdir: pathlib.Path) -> pathlib.Path:
    """Stage an install prefix under DESTDIR without leaking drive/root syntax."""
    if not prefix.is_absolute():
        return destdir / prefix

    anchor = pathlib.Path(prefix.anchor)
    try:
        relative_prefix = prefix.relative_to(anchor)
    except ValueError:
        relative_prefix = pathlib.Path(*prefix.parts[1:])

    return destdir / relative_prefix


def copytree_filtered(src: pathlib.Path, dest: pathlib.Path, verbose=False) -> None:
    """Copy a tree while excluding generated dependency/cache directories."""
    shutil.copytree(
        str(src),
        str(dest),
        ignore=MCP_COPY_IGNORE,
        dirs_exist_ok=True,
    )
    if verbose:
        print(f"  Copied {src} -> {dest}")


# ---------------------------------------------------------------------------
# Windows Build
# ---------------------------------------------------------------------------

class WindowsBuilder:
    """Build LOC on Windows using MSVC via build.bat."""

    def __init__(self, debug=False, verbose=False):
        self.debug = debug
        self.verbose = verbose

    @property
    def name(self) -> str:
        return "Windows (MSVC)"

    def check_prerequisites(self) -> bool:
        """Check that cl.exe is available or VS can be found."""
        if check_tool("cl"):
            return True
        # Check for vswhere
        vswhere = pathlib.Path(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
        if vswhere.exists():
            return True
        print("ERROR: MSVC (cl.exe) not found and vswhere.exe not available.")
        print("       Install Visual Studio 2019/2022 with 'Desktop development with C++' workload.")
        return False

    def build(self) -> bool:
        """Run build.bat to compile everything."""
        print(f"\n{'='*60}")
        print(f"  Building LOC for {self.name}")
        print(f"{'='*60}\n")

        build_bat = PROJECT_ROOT / "build.bat"
        if not build_bat.exists():
            print(f"ERROR: {build_bat} not found.")
            return False

        cmd = ["cmd", "/c", str(build_bat)]
        result = run_command(cmd, verbose=self.verbose, timeout=300)

        if result.returncode != 0:
            print("BUILD FAILED")
            if result.stdout:
                print(result.stdout)
            if result.stderr:
                print(result.stderr)
            return False

        print("Build successful.\n")
        return True

    def build_targets(self) -> dict:
        """Return expected binary paths after build."""
        return {
            "loc": PROJECT_ROOT / "loc.exe",
            "loc_service": PROJECT_ROOT / "loc_service.exe",
            "test_phase1": TEST_DIR / "test_phase1.exe",
            "test_phase2": TEST_DIR / "test_phase2.exe",
            "test_phase3": TEST_DIR / "test_phase3.exe",
            "test_phase4": TEST_DIR / "test_phase4.exe",
            "test_phase5": TEST_DIR / "test_phase5.exe",
            "test_phase6": TEST_DIR / "test_phase6.exe",
            "race_tester": TEST_DIR / "loc_service_race_tester.exe",
        }

    def run_tests(self) -> bool:
        """Run tests using tests/runner.py."""
        runner = TEST_DIR / "runner.py"
        if not runner.exists():
            print(f"ERROR: {runner} not found.")
            return False

        print(f"\n{'='*60}")
        print(f"  Running all test phases ({self.name})")
        print(f"{'='*60}\n")

        cmd = [sys.executable, str(runner)]
        result = run_command(cmd, verbose=self.verbose, timeout=600)

        if result.returncode != 0:
            print("TEST SUITE FAILED")
            if result.stdout:
                print(result.stdout)
            if result.stderr:
                print(result.stderr)
            return False

        print("All tests passed.\n")
        return True


# ---------------------------------------------------------------------------
# WSL/Linux Build
# ---------------------------------------------------------------------------

class LinuxBuilder:
    """Build LOC on WSL/Linux using Makefile."""

    def __init__(self, debug=False, tsan=False, verbose=False):
        self.debug = debug
        self.tsan = tsan
        self.verbose = verbose

    @property
    def name(self) -> str:
        return f"WSL/Linux{' (TSAN)' if self.tsan else ''}"

    def check_prerequisites(self) -> bool:
        """Check that g++ or clang++ is available."""
        if check_tool("g++") or check_tool("clang++"):
            return True
        print("ERROR: Neither g++ nor clang++ found.")
        print("       Install build-essential: sudo apt install build-essential")
        return False

    def build(self) -> bool:
        """Run make to compile everything."""
        print(f"\n{'='*60}")
        print(f"  Building LOC for {self.name}")
        print(f"{'='*60}\n")

        makefile = PROJECT_ROOT / "Makefile"
        if not makefile.exists():
            print(f"ERROR: {makefile} not found.")
            return False

        target = "tsan" if self.tsan else ""
        if self.debug:
            env = os.environ.copy()
            env["CXXFLAGS"] = "-std=c++17 -Wall -Wextra -O0 -g -pthread"
        else:
            env = None

        cmd = ["make", target] if target else ["make"]
        result = run_command(cmd, cwd=str(PROJECT_ROOT), verbose=self.verbose, timeout=300, env=env)

        if result.returncode != 0:
            print("BUILD FAILED")
            if result.stdout:
                print(result.stdout)
            if result.stderr:
                print(result.stderr)
            return False

        print("Build successful.\n")
        return True

    def build_targets(self) -> dict:
        """Return expected binary paths after build."""
        ext = ""
        return {
            "loc": PROJECT_ROOT / f"loc{ext}",
            "loc_service": PROJECT_ROOT / f"loc_service{ext}",
            "test_phase1": TEST_DIR / f"test_phase1{ext}",
            "test_phase2": TEST_DIR / f"test_phase2{ext}",
            "test_phase3": TEST_DIR / f"test_phase3{ext}",
            "test_phase4": TEST_DIR / f"test_phase4{ext}",
            "test_phase5": TEST_DIR / f"test_phase5{ext}",
            "test_phase6": TEST_DIR / f"test_phase6{ext}",
            "race_tester": TEST_DIR / f"loc_service_race_tester{ext}",
        }

    def run_tests(self) -> bool:
        """Run tests via make test."""
        print(f"\n{'='*60}")
        print(f"  Running all test phases ({self.name})")
        print(f"{'='*60}\n")

        cmd = ["make", "test"]
        result = run_command(cmd, cwd=str(PROJECT_ROOT), verbose=self.verbose, timeout=600)

        if result.returncode != 0:
            print("TEST SUITE FAILED")
            if result.stdout:
                print(result.stdout)
            if result.stderr:
                print(result.stderr)
            return False

        print("All tests passed.\n")
        return True


# ---------------------------------------------------------------------------
# MCP Server Builders
# ---------------------------------------------------------------------------

def build_python_mcp(verbose=False) -> bool:
    """Build the Python MCP server package (install dependencies, verify)."""
    print(f"\n  --- Python MCP Server (pip package) ---")

    setup_file = MCP_PYTHON_DIR / "pyproject.toml"
    if not setup_file.exists():
        print(f"  WARNING: {setup_file} not found, skipping.")
        return False

    # Ensure pip build is available
    if not check_tool("pip"):
        print("  WARNING: pip not found, skipping Python MCP server build.")
        return False

    # Install build dependencies
    result = run_command(
        [sys.executable, "-m", "pip", "install", "build", "wheel"],
        verbose=verbose,
        timeout=60,
    )
    if result.returncode != 0:
        print("  WARNING: Failed to install build tools for Python MCP server.")
        return False

    # Build the package
    result = run_command(
        [sys.executable, "-m", "build", str(MCP_PYTHON_DIR), "--outdir", str(PACKAGE_DIR / "python")],
        verbose=verbose,
        timeout=120,
    )
    if result.returncode != 0:
        print("  WARNING: Failed to build Python MCP server package.")
        return False

    print("  Python MCP server package built.\n")
    return True


def build_node_mcp(verbose=False) -> bool:
    """Build the Node.js MCP server package (install deps, pack)."""
    print(f"\n  --- Node.js MCP Server (npm package) ---")

    pkg_file = MCP_NODE_DIR / "package.json"
    if not pkg_file.exists():
        print(f"  WARNING: {pkg_file} not found, skipping.")
        return False

    if not check_tool("npm"):
        print("  WARNING: npm not found, skipping Node.js MCP server build.")
        return False

    # Install dependencies
    result = run_command(
        ["npm", "install", "--production"],
        cwd=str(MCP_NODE_DIR),
        verbose=verbose,
        timeout=120,
    )
    if result.returncode != 0:
        print("  WARNING: npm install failed for Node.js MCP server.")
        return False

    # Ensure destination directory exists
    npm_dest = PACKAGE_DIR / "node"
    npm_dest.mkdir(parents=True, exist_ok=True)

    # Pack the package
    result = run_command(
        ["npm", "pack", "--pack-destination", str(npm_dest)],
        cwd=str(MCP_NODE_DIR),
        verbose=verbose,
        timeout=60,
    )
    if result.returncode != 0:
        print("  WARNING: npm pack failed for Node.js MCP server.")
        return False

    print("  Node.js MCP server package built.\n")
    return True


# ---------------------------------------------------------------------------
# Packaging
# ---------------------------------------------------------------------------

def create_package(platform_name: str, builder, include_mcp: bool,
                   debug: bool, verbose: bool) -> bool:
    """Create a release package with LOC binaries and MCP servers."""
    print(f"\n{'='*60}")
    print(f"  Packaging LOC for {platform_name}")
    print(f"{'='*60}\n")

    PACKAGE_DIR.mkdir(parents=True, exist_ok=True)
    build_label = "debug" if debug else "release"
    base_name = f"loc-{platform_name}-{build_label}"
    dist_dir = PACKAGE_DIR / base_name
    bin_dir = dist_dir / "bin"
    mcp_dir = dist_dir / "mcp"
    bin_dir.mkdir(parents=True, exist_ok=True)

    # Copy binaries
    targets = builder.build_targets()
    bin_map = {
        "loc": targets.get("loc"),
        "loc_service": targets.get("loc_service"),
    }
    for name, src in bin_map.items():
        if src and src.exists():
            dest = bin_dir / src.name
            shutil.copy2(str(src), str(dest))
            if verbose:
                print(f"  Copied {src.name} -> {dest}")
        else:
            print(f"  WARNING: {name} not found at {src}")

    # Copy MCP servers
    if include_mcp:
        mcp_dist = mcp_dir
        mcp_dist.mkdir(parents=True, exist_ok=True)

        for src_dir, label in [(MCP_PYTHON_DIR, "python"), (MCP_NODE_DIR, "node")]:
            if src_dir.exists():
                dest = mcp_dist / label
                copytree_filtered(src_dir, dest, verbose=verbose)

        # Copy generated wheels/packs
        for pkg_src in [PACKAGE_DIR / "python", PACKAGE_DIR / "node"]:
            if pkg_src.exists():
                dest = mcp_dist / pkg_src.name
                shutil.copytree(str(pkg_src), str(dest), dirs_exist_ok=True)
                if verbose:
                    print(f"  Copied packages -> {dest}")

    # Copy documentation
    for doc in ["README.md", "AGENTS_FORTOOL.md", "LOC_SPEC.md", "LICENSE"]:
        src = PROJECT_ROOT / doc
        if src.exists():
            shutil.copy2(str(src), str(dist_dir / src.name))

    # Create archive
    archive_path = PACKAGE_DIR / base_name
    if platform_name == "windows":
        # ZIP
        shutil.make_archive(str(archive_path), "zip", str(PACKAGE_DIR), base_name)
        archive_file = pathlib.Path(f"{archive_path}.zip")
        if verbose:
            print(f"  Created {archive_file}")
    else:
        # tar.gz
        shutil.make_archive(str(archive_path), "gztar", str(PACKAGE_DIR), base_name)
        archive_file = pathlib.Path(f"{archive_path}.tar.gz")
        if verbose:
            print(f"  Created {archive_file}")

    print(f"\nPackage created: {archive_file}\n")
    return True


# ---------------------------------------------------------------------------
# Install / Uninstall
# ---------------------------------------------------------------------------

def install_windows(prefix: pathlib.Path, verbose: bool) -> bool:
    """Install LOC and MCP servers on Windows."""
    print(f"\nInstalling to: {prefix}\n")

    bin_dir = prefix / "bin"
    mcp_dir = prefix / "mcp"

    bin_dir.mkdir(parents=True, exist_ok=True)

    # Copy loc.exe and loc_service.exe
    for exe_name in ["loc.exe", "loc_service.exe"]:
        src = PROJECT_ROOT / exe_name
        if src.exists():
            shutil.copy2(str(src), str(bin_dir / exe_name))
            print(f"  {exe_name} -> {bin_dir}")
        else:
            print(f"  WARNING: {exe_name} not found. Run 'build' first.")

    # Copy MCP servers
    if MCP_PYTHON_DIR.exists():
        dest = mcp_dir / "python"
        copytree_filtered(MCP_PYTHON_DIR, dest, verbose=verbose)
        print(f"  Python MCP server -> {dest}")
        # Also pip-install it
        if check_tool("pip"):
            subprocess.run(
                [sys.executable, "-m", "pip", "install", "-e", str(MCP_PYTHON_DIR)],
                capture_output=not verbose,
            )
            print("  Python MCP server (pip editable install)")

    if MCP_NODE_DIR.exists():
        dest = mcp_dir / "node"
        copytree_filtered(MCP_NODE_DIR, dest, verbose=verbose)
        print(f"  Node.js MCP server -> {dest}")
        # npm link
        if check_tool("npm"):
            subprocess.run(
                ["npm", "link"],
                cwd=str(MCP_NODE_DIR),
                capture_output=not verbose,
            )
            print("  Node.js MCP server (npm link)")

    # Add to PATH reminder
    print(f"\n  Make sure {bin_dir} is in your PATH to use loc from anywhere.")
    print(f"\nInstallation complete.\n")
    return True


def install_linux(prefix: pathlib.Path, verbose: bool) -> bool:
    """Install LOC and MCP servers on WSL/Linux."""
    print(f"\nInstalling to: {prefix}\n")

    # Install via make
    cmd = ["make", "install", f"PREFIX={prefix}"]
    if os.geteuid() != 0 and str(prefix).startswith("/usr"):
        cmd.insert(0, "sudo")

    result = run_command(cmd, cwd=str(PROJECT_ROOT), verbose=verbose, timeout=60)
    if result.returncode != 0:
        print("  WARNING: make install failed.")

    # Copy MCP servers
    mcp_dir = prefix / "mcp"
    mcp_dir.mkdir(parents=True, exist_ok=True)

    if MCP_PYTHON_DIR.exists():
        dest = mcp_dir / "python"
        copytree_filtered(MCP_PYTHON_DIR, dest, verbose=verbose)
        print(f"  Python MCP server -> {dest}")

    if MCP_NODE_DIR.exists():
        dest = mcp_dir / "node"
        copytree_filtered(MCP_NODE_DIR, dest, verbose=verbose)
        print(f"  Node.js MCP server -> {dest}")

    print(f"\nInstallation complete.\n")
    return True


def uninstall_windows(prefix: pathlib.Path, verbose: bool) -> bool:
    """Uninstall LOC from Windows."""
    bin_dir = prefix / "bin"
    mcp_dir = prefix / "mcp"

    for exe_name in ["loc.exe", "loc_service.exe"]:
        target = bin_dir / exe_name
        if target.exists():
            target.unlink()
            print(f"  Removed {target}")

    if mcp_dir.exists():
        shutil.rmtree(mcp_dir, ignore_errors=True)
        print(f"  Removed {mcp_dir}")

    return True


def uninstall_linux(prefix: pathlib.Path, verbose: bool) -> bool:
    """Uninstall LOC from WSL/Linux."""
    cmd = ["make", "uninstall", f"PREFIX={prefix}"]
    if os.geteuid() != 0 and str(prefix).startswith("/usr"):
        cmd.insert(0, "sudo")

    result = run_command(cmd, cwd=str(PROJECT_ROOT), verbose=verbose, timeout=60)
    if result.returncode != 0:
        print("  WARNING: make uninstall had issues.")

    mcp_dir = prefix / "mcp"
    if mcp_dir.exists():
        shutil.rmtree(mcp_dir, ignore_errors=True)
        print(f"  Removed {mcp_dir}")

    return True


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(
        description="LOC Build & Installation System",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=r"""
Examples:
  python build_system.py build
  python build_system.py build --wsl
  python build_system.py test --skip-mcp
  python build_system.py package --prefix ~/.local
  python build_system.py install --prefix "%USERPROFILE%\Tools\loc"
  python build_system.py all --verbose
        """,
    )
    parser.add_argument(
        "command",
        nargs="?",
        default="all",
        choices=["build", "test", "package", "install", "uninstall", "clean", "all"],
        help="Command to execute (default: all)",
    )
    parser.add_argument(
        "--wsl", action="store_true", dest="force_wsl",
        help="Force build for WSL/Linux",
    )
    parser.add_argument(
        "--windows", action="store_true", dest="force_windows",
        help="Force build for Windows",
    )
    parser.add_argument(
        "--prefix", type=str, default=None,
        help="Install prefix (default: auto-detect based on platform)",
    )
    parser.add_argument(
        "--destdir", type=str, default=None,
        help="Staging root for install",
    )
    parser.add_argument(
        "--mcp-only", action="store_true", dest="mcp_only",
        help="Only build/install MCP server components",
    )
    parser.add_argument(
        "--skip-mcp", action="store_true", dest="skip_mcp",
        help="Skip MCP server packaging",
    )
    parser.add_argument(
        "--skip-tests", action="store_true", dest="skip_tests",
        help="Skip test execution",
    )
    parser.add_argument(
        "--debug", action="store_true",
        help="Build with debug flags",
    )
    parser.add_argument(
        "--tsan", action="store_true",
        help="Build with ThreadSanitizer (WSL/Linux only)",
    )
    parser.add_argument(
        "--json", action="store_true",
        help="Output results as JSON",
    )
    parser.add_argument(
        "--verbose", "-v", action="store_true",
        help="Verbose output",
    )

    args = parser.parse_args()
    result = {"command": args.command, "status": "ok", "steps": {}}

    # Platform detection
    native_platform = detect_platform()

    if args.force_wsl:
        platform_name = "wsl"
    elif args.force_windows:
        platform_name = "windows"
    else:
        platform_name = native_platform

    is_nix = platform_name in ("wsl", "linux")

    # Determine prefix
    if args.prefix:
        install_prefix = pathlib.Path(args.prefix)
    elif is_nix:
        install_prefix = LINUX_DEFAULT_PREFIX
    else:
        install_prefix = WINDOWS_DEFAULT_PREFIX

    if args.destdir:
        install_prefix = apply_destdir(install_prefix, pathlib.Path(args.destdir))

    # Select builder
    if is_nix:
        builder = LinuxBuilder(debug=args.debug, tsan=args.tsan, verbose=args.verbose)
    else:
        builder = WindowsBuilder(debug=args.debug, verbose=args.verbose)

    # Determine what to do
    command = args.command

    # MCP-only mode
    if args.mcp_only:
        print("MCP-only mode: building MCP server components only.")
        python_ok = build_python_mcp(verbose=args.verbose)
        node_ok = build_node_mcp(verbose=args.verbose)
        mcp_ok = python_ok and node_ok

        result["steps"]["mcp_python"] = "ok" if python_ok else "failed"
        result["steps"]["mcp_node"] = "ok" if node_ok else "failed"
        if not mcp_ok:
            result["status"] = "failed"

        if args.json:
            print(json.dumps(result, indent=2))
        return 0 if mcp_ok else 1

    # Execute command
    if command in ("build", "package", "all"):
        if not args.mcp_only:
            if not builder.check_prerequisites():
                print(f"ERROR: Prerequisites not met for {builder.name}.")
                result["status"] = "failed"
                if args.json:
                    print(json.dumps(result, indent=2))
                return 1

            ok = builder.build()
            result["steps"]["build"] = "ok" if ok else "failed"
            if not ok:
                result["status"] = "failed"
                if args.json:
                    print(json.dumps(result, indent=2))
                return 1

    if command in ("test", "package", "all"):
        if not args.skip_tests:
            ok = builder.run_tests()
            result["steps"]["test"] = "ok" if ok else "failed"
            if not ok:
                result["status"] = "failed"
                if args.json:
                    print(json.dumps(result, indent=2))
                return 1
        else:
            result["steps"]["test"] = "skipped"

    if command == "test":
        print("Test phase complete.\n")
        result["status"] = "ok"
        if args.json:
            print(json.dumps(result, indent=2))
        return 0

    if command in ("package", "all"):
        mcp_ok = True
        if not args.skip_mcp:
            python_ok = build_python_mcp(verbose=args.verbose)
            node_ok = build_node_mcp(verbose=args.verbose)
            mcp_ok = python_ok and node_ok
            result["steps"]["mcp_python"] = "ok" if python_ok else "failed"
            result["steps"]["mcp_node"] = "ok" if node_ok else "failed"
            if not mcp_ok:
                result["status"] = "failed"
                if args.json:
                    print(json.dumps(result, indent=2))
                return 1

        ok = create_package(
            platform_name, builder,
            include_mcp=not args.skip_mcp,
            debug=args.debug,
            verbose=args.verbose,
        )
        result["steps"]["package"] = "ok" if ok else "failed"
        if not ok:
            result["status"] = "failed"
            if args.json:
                print(json.dumps(result, indent=2))
            return 1

    if command in ("install",):
        if is_nix:
            ok = install_linux(install_prefix, verbose=args.verbose)
        else:
            ok = install_windows(install_prefix, verbose=args.verbose)
        result["steps"]["install"] = "ok" if ok else "failed"
        if not ok:
            result["status"] = "failed"

    if command == "uninstall":
        if is_nix:
            ok = uninstall_linux(install_prefix, verbose=args.verbose)
        else:
            ok = uninstall_windows(install_prefix, verbose=args.verbose)
        result["steps"]["uninstall"] = "ok" if ok else "failed"

    if command == "clean":
        if is_nix:
            cmd = ["make", "clean"]
        else:
            cmd = ["cmd", "/c", "if", "exist", "*.exe", "del", "/Q", "*.exe"]
        run_command(cmd, cwd=str(PROJECT_ROOT), verbose=args.verbose, timeout=30)
        run_command(cmd, cwd=str(TEST_DIR), verbose=args.verbose, timeout=30)

        for pattern in ["*.obj", "*.o", "*.pdb", "*.ilk"]:
            for f in PROJECT_ROOT.rglob(pattern):
                if f.is_file():
                    f.unlink()
        print("Clean complete.\n")
        result["steps"]["clean"] = "ok"

    if args.json:
        print(json.dumps(result, indent=2))

    return 0 if result["status"] == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())
