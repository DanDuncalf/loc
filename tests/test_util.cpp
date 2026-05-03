// tests/test_util.cpp
// Shared test utilities for LOC test suites.

#include "test_util.h"

#include <filesystem>
#include <fstream>

#include "../src/loc_builder.h"

namespace fs = std::filesystem;

namespace loc_test {

bool BuildFixtureIndex(const fs::path& root_path) {
    fs::remove_all(root_path / ".LOC");
    loc::IndexBuilder::Options opts;
    opts.root_path = root_path.string();
    loc::IndexBuilder builder(opts);
    loc::BuildResult result = builder.BuildFull();
    return result.success;
}

void RemoveFixtureIndex(const fs::path& root_path) {
    fs::remove_all(root_path / ".LOC");
}

fs::path CreateTempProject() {
    static int counter = 0;
    fs::path tmp = fs::temp_directory_path() /
                   ("loc_test_project_" + std::to_string(counter++));
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    {
        std::ofstream f(tmp / "main.cpp");
        f << "int main() { return 0; }\n";
    }
    {
        std::ofstream f(tmp / "utils.h");
        f << "#pragma once\nvoid helper();\n";
    }
    {
        std::ofstream f(tmp / "utils.cpp");
        f << "#include \"utils.h\"\nvoid helper() {}\n";
    }
    return tmp;
}

void CleanupTempProject(const fs::path& path) {
    fs::remove_all(path);
}

}  // namespace loc_test
