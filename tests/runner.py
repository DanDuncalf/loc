#!/usr/bin/env python3
"""Unified build and test harness for LOC.

Runs all test phases in order, manages stale state, and writes test.results.
"""

import argparse
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile


PROJECT_ROOT = pathlib.Path(__file__).parent.parent.resolve()
BUILD_BAT = PROJECT_ROOT / "build.bat"
TEST_DIR = PROJECT_ROOT / "tests"
RESULTS_FILE = PROJECT_ROOT / "test.results"


def run_command(cmd, cwd=None, timeout=300):
    """Run a command and return (returncode, stdout, stderr)."""
    try:
        result = subprocess.run(
            cmd,
            cwd=cwd,
            capture_output=True,
            text=True,
            timeout=timeout,
            shell=isinstance(cmd, str),
        )
        return result.returncode, result.stdout, result.stderr
    except subprocess.TimeoutExpired:
        return -1, "", "Timeout"


def build_binaries():
    """Invoke build.bat to compile main binaries and test executables."""
    print("Building binaries...")
    code, out, err = run_command(["cmd", "/c", str(BUILD_BAT)], cwd=PROJECT_ROOT, timeout=300)
    if code != 0:
        print("BUILD FAILED")
        if out:
            print(out)
        if err:
            print(err)
        return False
    print("Build successful.\n")
    return True


def cleanup_stale_state():
    """Remove stale .LOC indexes, temp dirs, and orphaned processes."""
    print("Cleaning stale service/test state...")

    # Fixture .LOC
    fixture_loc = PROJECT_ROOT / "tests" / "fixtures" / "corpus_mixed_lang" / ".LOC"
    if fixture_loc.exists():
        shutil.rmtree(fixture_loc)

    # Local test_output
    test_output = PROJECT_ROOT / "test_output"
    if test_output.exists():
        shutil.rmtree(test_output)

    # Temp directories created by test suites
    temp_dir = pathlib.Path(tempfile.gettempdir())
    try:
        for p in temp_dir.iterdir():
            if p.is_dir() and p.name.endswith("_loc_test"):
                shutil.rmtree(p, ignore_errors=True)
            if p.is_dir() and p.name.startswith("loc_test_project_"):
                shutil.rmtree(p, ignore_errors=True)
    except OSError:
        pass

    # Orphaned test/service processes
    for proc in ["loc_service.exe", "test_phase4.exe", "test_phase5.exe"]:
        subprocess.run(
            ["taskkill", "/F", "/IM", proc],
            capture_output=True,
        )

    print("Cleanup complete.\n")


def parse_test_counts(output):
    """Extract pass/fail counts from test executable output."""
    # Phase 1-3 format: "Phase N Tests: X passed, Y failed"
    m = re.search(r"(\d+)\s+passed,\s+(\d+)\s+failed", output)
    if m:
        return int(m.group(1)), int(m.group(2))

    # Phase 4-5 format: count PASS:/FAIL: lines
    pass_count = len(re.findall(r"^PASS:", output, re.MULTILINE))
    fail_count = len(re.findall(r"^FAIL:", output, re.MULTILINE))
    return pass_count, fail_count


def run_suite(name, exe_path):
    """Execute a single test suite and return result metadata."""
    print(f"Running {name}...")
    if str(exe_path).endswith(".py"):
        code, out, err = run_command([sys.executable, str(exe_path)], cwd=PROJECT_ROOT, timeout=120)
    else:
        code, out, err = run_command([str(exe_path)], cwd=PROJECT_ROOT, timeout=120)
    combined = out + "\n" + err
    print(combined)

    passed, failed = parse_test_counts(combined)
    skipped = "SKIP" in combined or "skipped" in combined.lower()

    return {
        "name": name,
        "returncode": code,
        "passed": passed,
        "failed": failed,
        "skipped": skipped,
        "output": combined,
    }


def write_results(results):
    """Write per-suite results to test.results."""
    total_passed = 0
    total_failed = 0
    with open(RESULTS_FILE, "w") as f:
        for r in results:
            f.write(f"{r['name']}: passed={r['passed']}, failed={r['failed']}\n")
            total_passed += r["passed"]
            total_failed += r["failed"]
        f.write(f"\nTotal: passed={total_passed}, failed={total_failed}\n")
    print(f"Results written to {RESULTS_FILE}\n")


def main():
    parser = argparse.ArgumentParser(description="LOC Unified Test Runner")
    parser.add_argument(
        "--repair",
        action="store_true",
        help="Clean stale service/test state and exit",
    )
    parser.add_argument(
        "--wsl",
        action="store_true",
        help="Also run WSL tests (placeholder)",
    )
    args = parser.parse_args()

    if args.repair:
        cleanup_stale_state()
        return 0

    # Isolate temp directories for this test run.
    original_temp = os.environ.get("TEMP")
    original_tmp = os.environ.get("TMP")
    temp_base = tempfile.mkdtemp(prefix="loc_runner_")
    os.environ["TEMP"] = temp_base
    os.environ["TMP"] = temp_base

    try:
        cleanup_stale_state()

        if not build_binaries():
            return 1

        suites = [
            ("phase1", TEST_DIR / "test_phase1.exe"),
            ("phase2", TEST_DIR / "test_phase2.exe"),
            ("phase3", TEST_DIR / "test_phase3.exe"),
            ("phase4", TEST_DIR / "test_phase4.exe"),
            ("phase5", TEST_DIR / "test_phase5.exe"),
            ("phase6", TEST_DIR / "test_phase6.exe"),
            ("human_output", TEST_DIR / "test_human_output.py"),
        ]

        results = []
        any_failed = False

        for name, exe in suites:
            if not exe.exists():
                print(f"ERROR: {exe} not found after build")
                any_failed = True
                results.append({
                    "name": name,
                    "returncode": -1,
                    "passed": 0,
                    "failed": 1,
                    "skipped": False,
                    "output": "",
                })
                continue

            result = run_suite(name, exe)
            results.append(result)

            if result["returncode"] != 0 or result["failed"] > 0:
                any_failed = True
            if result["skipped"]:
                print(f"ERROR: {name} has skipped tests")
                any_failed = True

        write_results(results)

        cleanup_stale_state()

        if args.wsl:
            print("WSL tests: placeholder (not implemented)\n")

        return 1 if any_failed else 0
    finally:
        # Restore original temp environment.
        if original_temp is not None:
            os.environ["TEMP"] = original_temp
        else:
            os.environ.pop("TEMP", None)
        if original_tmp is not None:
            os.environ["TMP"] = original_tmp
        else:
            os.environ.pop("TMP", None)
        shutil.rmtree(temp_base, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
