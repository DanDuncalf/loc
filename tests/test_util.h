// tests/test_util.h
// Shared test utilities for LOC test suites.

#ifndef TESTS_TEST_UTIL_H_
#define TESTS_TEST_UTIL_H_

#include <filesystem>
#include <string>

namespace loc_test {

// Builds a .LOC index for the given fixture directory.
// Returns true on success.  Removes any existing .LOC first.
bool BuildFixtureIndex(const std::filesystem::path& root_path);

// Removes the .LOC directory from the given fixture directory.
void RemoveFixtureIndex(const std::filesystem::path& root_path);

// Creates a temporary project directory with some source files.
// Returns the path to the created directory.
std::filesystem::path CreateTempProject();

// Removes a temporary project directory created by CreateTempProject.
void CleanupTempProject(const std::filesystem::path& path);

}  // namespace loc_test

#endif  // TESTS_TEST_UTIL_H_
