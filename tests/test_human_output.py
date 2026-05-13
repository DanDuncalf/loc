#!/usr/bin/env python3
"""Human CLI output tests for LOC --files and --context."""

import os
import pathlib
import subprocess
import sys
import tempfile


def run_loc(args, cwd=None):
    """Run loc.exe with the given args and return (returncode, stdout, stderr)."""
    project_root = pathlib.Path(__file__).parent.parent.resolve()
    loc_exe = project_root / "loc.exe"
    if not loc_exe.exists():
        print(f"FAIL: loc.exe not found at {loc_exe}")
        return -1, "", "loc.exe not found"
    cmd = [str(loc_exe)] + args
    result = subprocess.run(cmd, capture_output=True, text=True, cwd=cwd)
    return result.returncode, result.stdout, result.stderr


def test_human_files_only():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text(
            "void foo() {}\nvoid bar() { foo(); }\n"
        )
        (tmp / "src" / "util.cpp").write_text(
            "int foo = 42;\n"
        )

        code, out, err = run_loc(["foo", "--files"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanFilesOnly (exit code {code})")
            print(combined)
            return False

        lines = [ln.strip() for ln in combined.splitlines() if ln.strip()]
        # Should contain matching file paths
        files = [ln for ln in lines if "main.cpp" in ln or "util.cpp" in ln]
        if len(files) < 2:
            print("FAIL: TestHumanFilesOnly - expected both main.cpp and util.cpp")
            print(combined)
            return False

        # Should not contain line numbers / match markers like ">>>"
        for ln in lines:
            if ">>>" in ln:
                print("FAIL: TestHumanFilesOnly - found match marker in --files output")
                print(combined)
                return False

        print("PASS: TestHumanFilesOnly")
        return True


def test_human_context():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text(
            "// line 1\n"
            "// line 2\n"
            "void foo() {}\n"
            "// line 4\n"
            "// line 5\n"
            "void bar() { foo(); }\n"
            "// line 7\n"
        )

        code, out, err = run_loc(["foo", "--context", "2"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanContext (exit code {code})")
            print(combined)
            return False

        # Should contain context lines around the match
        if "line 1" not in combined or "line 2" not in combined:
            print("FAIL: TestHumanContext - missing before context")
            print(combined)
            return False
        if "line 4" not in combined or "line 5" not in combined:
            print("FAIL: TestHumanContext - missing after context")
            print(combined)
            return False

        print("PASS: TestHumanContext")
        return True


def test_human_context_default():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text(
            "// a\n"
            "// b\n"
            "void foo() {}\n"
            "// c\n"
            "// d\n"
        )

        code, out, err = run_loc(["foo", "--context"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanContextDefault (exit code {code})")
            print(combined)
            return False

        # Default context is 2 lines before and after
        if "// a" not in combined or "// b" not in combined:
            print("FAIL: TestHumanContextDefault - missing before context")
            print(combined)
            return False
        if "// c" not in combined or "// d" not in combined:
            print("FAIL: TestHumanContextDefault - missing after context")
            print(combined)
            return False

        print("PASS: TestHumanContextDefault")
        return True


def test_human_kind_function():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text(
            "void foo() {}\n"
            "int bar = 42;\n"
            "class Baz {};\n"
        )

        code, out, err = run_loc(["foo", str(tmp / "src"), "--kind", "function"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanKindFunction (exit code {code})")
            print(combined)
            return False

        if "foo()" not in combined:
            print("FAIL: TestHumanKindFunction - expected foo function")
            print(combined)
            return False
        if "int bar = 42" in combined:
            print("FAIL: TestHumanKindFunction - bar should be filtered out")
            print(combined)
            return False

        print("PASS: TestHumanKindFunction")
        return True


def test_human_kind_class():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text(
            "void foo() {}\n"
            "int bar = 42;\n"
            "class Baz {};\n"
        )

        code, out, err = run_loc(["Baz", str(tmp / "src"), "--kind", "class"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanKindClass (exit code {code})")
            print(combined)
            return False

        if "class Baz" not in combined:
            print("FAIL: TestHumanKindClass - expected class Baz")
            print(combined)
            return False
        if "foo()" in combined:
            print("FAIL: TestHumanKindClass - foo should be filtered out")
            print(combined)
            return False

        print("PASS: TestHumanKindClass")
        return True


def test_human_bare_directory_name_is_search_term():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text("int src_value = 1;\n")

        code, out, err = run_loc(["src", "--files"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanBareDirectoryNameIsSearchTerm (exit code {code})")
            print(combined)
            return False

        if "Searching for pattern: src" not in combined:
            print("FAIL: TestHumanBareDirectoryNameIsSearchTerm - expected locate mode")
            print(combined)
            return False
        if "Counting lines of code" in combined:
            print("FAIL: TestHumanBareDirectoryNameIsSearchTerm - should not enter count mode")
            print(combined)
            return False
        if "main.cpp" not in combined:
            print("FAIL: TestHumanBareDirectoryNameIsSearchTerm - expected src match")
            print(combined)
            return False

        print("PASS: TestHumanBareDirectoryNameIsSearchTerm")
        return True


def test_human_count_summary_tree_modes():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text("int main() { return 0; }\n")
        (tmp / "src" / "util.py").write_text("def helper():\n    return 1\n")

        code, out, err = run_loc(["--count", "src"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0 or "Lines of Code (LOC) Report" not in combined:
            print("FAIL: TestHumanCountSummaryTreeModes - --count did not report LOC")
            print(combined)
            return False

        code, out, err = run_loc(["--summary", "src"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0 or "Summary by File Type" not in combined:
            print("FAIL: TestHumanCountSummaryTreeModes - --summary did not report summary")
            print(combined)
            return False

        code, out, err = run_loc(["--tree", "src"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0 or "Directory Tree" not in combined:
            print("FAIL: TestHumanCountSummaryTreeModes - --tree did not report tree")
            print(combined)
            return False

        print("PASS: TestHumanCountSummaryTreeModes")
        return True


def test_human_conflicting_positional_path_and_path_flag():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text("void foo() {}\n")

        code, out, err = run_loc(["foo", "src", "--path", "src"], cwd=str(tmp))
        combined = out + "\n" + err
        if code == 0:
            print("FAIL: TestHumanConflictingPositionalPathAndPathFlag - expected failure")
            print(combined)
            return False
        if "Cannot specify both a positional path and --path" not in combined:
            print("FAIL: TestHumanConflictingPositionalPathAndPathFlag - missing conflict error")
            print(combined)
            return False

        print("PASS: TestHumanConflictingPositionalPathAndPathFlag")
        return True


def test_human_invalid_kind_role_rejected():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "src" / "main.cpp").write_text("void foo() {}\n")

        code, out, err = run_loc(["foo", "--kind", "unknown"], cwd=str(tmp))
        combined = out + "\n" + err
        if code == 0 or "--kind requires" not in combined:
            print("FAIL: TestHumanInvalidKindRoleRejected - invalid kind was accepted")
            print(combined)
            return False

        code, out, err = run_loc(["foo", "--role", "unknown"], cwd=str(tmp))
        combined = out + "\n" + err
        if code == 0 or "--role requires" not in combined:
            print("FAIL: TestHumanInvalidKindRoleRejected - invalid role was accepted")
            print(combined)
            return False

        print("PASS: TestHumanInvalidKindRoleRejected")
        return True


def test_human_ignores_generated_and_dependency_dirs():
    with tempfile.TemporaryDirectory(prefix="loc_human_test_") as tmp:
        tmp = pathlib.Path(tmp)
        (tmp / "src").mkdir()
        (tmp / "node_modules" / "pkg").mkdir(parents=True)
        (tmp / "dist").mkdir()
        (tmp / "src" / "main.cpp").write_text("void needle() {}\n")
        (tmp / "node_modules" / "pkg" / "noisy.js").write_text("function needle() {}\n")
        (tmp / "dist" / "noisy.js").write_text("function needle() {}\n")

        code, out, err = run_loc(["needle", "--files"], cwd=str(tmp))
        combined = out + "\n" + err
        if code != 0:
            print(f"FAIL: TestHumanIgnoresGeneratedAndDependencyDirs (exit code {code})")
            print(combined)
            return False
        if "main.cpp" not in combined:
            print("FAIL: TestHumanIgnoresGeneratedAndDependencyDirs - expected source match")
            print(combined)
            return False
        if "node_modules" in combined or "dist" in combined:
            print("FAIL: TestHumanIgnoresGeneratedAndDependencyDirs - ignored dirs were scanned")
            print(combined)
            return False
        if "Files with matches: 1" not in combined:
            print("FAIL: TestHumanIgnoresGeneratedAndDependencyDirs - expected exactly one matching file")
            print(combined)
            return False

        print("PASS: TestHumanIgnoresGeneratedAndDependencyDirs")
        return True


if __name__ == "__main__":
    passed = 0
    failed = 0
    for test_fn in [test_human_files_only, test_human_context, test_human_context_default,
                    test_human_kind_function, test_human_kind_class,
                    test_human_bare_directory_name_is_search_term,
                    test_human_count_summary_tree_modes,
                    test_human_conflicting_positional_path_and_path_flag,
                    test_human_invalid_kind_role_rejected,
                    test_human_ignores_generated_and_dependency_dirs]:
        if test_fn():
            passed += 1
        else:
            failed += 1
    print(f"\nHuman Output Tests: {passed} passed, {failed} failed")
    sys.exit(0 if failed == 0 else 1)
