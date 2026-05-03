// Phase 2 Scanner and Builder Unit Tests
// Compile with: cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase2.exe tests\test_phase2.cpp src\loc_scanner.cpp src\loc_builder.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp

#include <iostream>
#include <vector>
#include <string>
#include <string_view>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cassert>
#include <cstring>

#include "../src/loc_schema.h"
#include "../src/loc_arena.h"
#include "../src/loc_index.h"
#include "../src/loc_persist.h"
#include "../src/loc_scanner.h"
#include "../src/loc_builder.h"
#include "../src/loc_manifest.h"

namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

#define RUN_TEST(name) \
    do { \
        std::cout << "Running " #name "..." << std::endl; \
        if (name()) { \
            ++g_passed; \
            std::cout << "PASS: " #name << std::endl; \
        } else { \
            ++g_failed; \
            std::cout << "FAIL: " #name << std::endl; \
        } \
    } while (0)

// -------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------

fs::path GetTestOutputDir() {
    fs::path dir = "test_output";
    fs::create_directories(dir);
    return dir;
}

void CleanupTestOutput() {
    fs::remove_all("test_output");
}

fs::path CreateTempDir(const std::string& name) {
    fs::path dir = GetTestOutputDir() / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

std::string Filename(const std::string& rel) {
    return fs::path(rel).filename().string();
}

const loc::ScannedFile* FindFile(const std::vector<loc::ScannedFile>& files,
                                 const std::string& filename) {
    for (const auto& f : files) {
        if (Filename(f.relative_path) == filename) {
            return &f;
        }
    }
    return nullptr;
}

bool HasSymbol(const loc::ScannedFile& file, const std::string& text) {
    for (const auto& s : file.symbols) {
        if (s.text == text) return true;
    }
    return false;
}

// Minimal JSON field extractors (assumes quoted keys)
bool JsonFieldEqualsString(const std::string& json, const std::string& key,
                           const std::string& expected) {
    std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    size_t end = json.find('"', pos);
    if (end == std::string::npos) return false;
    return json.compare(pos, end - pos, expected) == 0;
}

bool JsonFieldIntGreater(const std::string& json, const std::string& key, int min_val) {
    std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    bool neg = false;
    if (pos < json.size() && json[pos] == '-') { neg = true; ++pos; }
    int64_t val = 0;
    bool has_digits = false;
    while (pos < json.size() && std::isdigit(static_cast<unsigned char>(json[pos]))) {
        has_digits = true;
        val = val * 10 + (json[pos] - '0');
        ++pos;
    }
    if (!has_digits) return false;
    if (neg) val = -val;
    return val > min_val;
}

bool JsonFieldIntEquals(const std::string& json, const std::string& key, int expected) {
    std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    if (pos == std::string::npos) return false;
    pos += pattern.size();
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    bool neg = false;
    if (pos < json.size() && json[pos] == '-') { neg = true; ++pos; }
    int64_t val = 0;
    bool has_digits = false;
    while (pos < json.size() && std::isdigit(static_cast<unsigned char>(json[pos]))) {
        has_digits = true;
        val = val * 10 + (json[pos] - '0');
        ++pos;
    }
    if (!has_digits) return false;
    if (neg) val = -val;
    return val == expected;
}

void CleanupFixtureLoc() {
    fs::remove_all("tests/fixtures/corpus_mixed_lang/.LOC");
}

// -------------------------------------------------------------------
// Scanner Tests
// -------------------------------------------------------------------

bool TestScannerMixedLang() {
    loc::Scanner::Options opts;
    opts.root_path = "tests/fixtures/corpus_mixed_lang";
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    bool ok = scanner.Scan(files, errors);
    if (!ok) return false;
    if (!errors.empty()) return false;

    std::vector<std::string> expected = {
        "math.cpp", "math.h", "main.py", "utils.js", "helpers.go", "README.md"
    };
    for (const auto& name : expected) {
        if (!FindFile(files, name)) {
            std::cerr << "Missing expected file: " << name << std::endl;
            return false;
        }
    }
    return true;
}

bool TestScannerSymbolsCpp() {
    loc::Scanner::Options opts;
    opts.root_path = "tests/fixtures/corpus_mixed_lang";
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    if (!scanner.Scan(files, errors)) return false;

    const loc::ScannedFile* file = FindFile(files, "math.cpp");
    if (!file) {
        std::cerr << "math.cpp not found" << std::endl;
        return false;
    }
    if (!HasSymbol(*file, "Add")) {
        std::cerr << "Missing symbol: Add" << std::endl;
        return false;
    }
    if (!HasSymbol(*file, "MathUtils")) {
        std::cerr << "Missing symbol: MathUtils" << std::endl;
        return false;
    }
    if (!HasSymbol(*file, "IsPrime")) {
        std::cerr << "Missing symbol: IsPrime" << std::endl;
        return false;
    }
    return true;
}

bool TestScannerSymbolsPython() {
    loc::Scanner::Options opts;
    opts.root_path = "tests/fixtures/corpus_mixed_lang";
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    if (!scanner.Scan(files, errors)) return false;

    const loc::ScannedFile* file = FindFile(files, "main.py");
    if (!file) {
        std::cerr << "main.py not found" << std::endl;
        return false;
    }
    if (!HasSymbol(*file, "calculate_sum")) {
        std::cerr << "Missing symbol: calculate_sum" << std::endl;
        return false;
    }
    if (!HasSymbol(*file, "DataProcessor")) {
        std::cerr << "Missing symbol: DataProcessor" << std::endl;
        return false;
    }
    return true;
}

bool TestScannerLineStarts() {
    loc::Scanner::Options opts;
    opts.root_path = "tests/fixtures/corpus_mixed_lang";
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    if (!scanner.Scan(files, errors)) return false;
    if (files.empty()) return false;

    for (const auto& f : files) {
        if (f.line_starts.empty()) {
            std::cerr << "Empty line_starts for " << f.relative_path << std::endl;
            return false;
        }
        if (f.line_starts[0] != 0) {
            std::cerr << "line_starts[0] != 0 for " << f.relative_path << std::endl;
            return false;
        }
    }
    return true;
}

bool TestScannerIgnoresDotLoc() {
    fs::path tmp = CreateTempDir("ignore_dotloc");
    fs::create_directories(tmp / ".LOC");
    {
        std::ofstream ofs(tmp / ".LOC" / "dummy.txt");
        ofs << "should be ignored";
    }
    fs::create_directories(tmp / "src");
    {
        std::ofstream ofs(tmp / "src" / "real.cpp");
        ofs << "int x;\n";
    }

    loc::Scanner::Options opts;
    opts.root_path = tmp.string();
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    if (!scanner.Scan(files, errors)) return false;
    if (!errors.empty()) return false;

    for (const auto& f : files) {
        fs::path p(f.relative_path);
        for (const auto& part : p) {
            if (part.string() == ".LOC") {
                std::cerr << "Found .LOC in relative_path: " << f.relative_path << std::endl;
                return false;
            }
        }
    }
    if (!FindFile(files, "real.cpp")) {
        std::cerr << "real.cpp not found" << std::endl;
        return false;
    }
    return true;
}

bool TestScannerBinarySkip() {
    fs::path tmp = CreateTempDir("binary_skip");
    fs::path binfile = tmp / "binary.dat";
    {
        std::ofstream ofs(binfile, std::ios::binary);
        char data[] = {'\x00', '\x01', '\x02', '\x03'};
        ofs.write(data, sizeof(data));
    }

    loc::Scanner::Options opts;
    opts.root_path = tmp.string();
    loc::Scanner scanner(opts);
    std::vector<loc::ScannedFile> files;
    std::vector<std::string> errors;
    if (!scanner.Scan(files, errors)) return false;

    for (const auto& f : files) {
        if (Filename(f.relative_path) == "binary.dat") {
            if (f.file_status != loc::FileStatus::kBinary) {
                std::cerr << "binary.dat found but status is not kBinary" << std::endl;
                return false;
            }
            return true; // found and marked binary is acceptable
        }
    }
    // Not present in output is also acceptable
    return true;
}

// -------------------------------------------------------------------
// Builder Tests
// -------------------------------------------------------------------

bool TestBuilderFull() {
    fs::path root = "tests/fixtures/corpus_mixed_lang";
    loc::IndexBuilder::Options opts;
    opts.root_path = root.string();
    loc::IndexBuilder builder(opts);
    loc::BuildResult result = builder.BuildFull();

    if (!result.success) {
        std::cerr << "BuildFull failed" << std::endl;
        return false;
    }
    if (result.manifest.source_file_count == 0) {
        std::cerr << "source_file_count is zero" << std::endl;
        return false;
    }

    fs::path loc_dir = root / ".LOC";
    if (!fs::exists(loc_dir)) {
        std::cerr << ".LOC directory missing" << std::endl;
        return false;
    }
    if (!fs::exists(loc_dir / "manifest.json")) {
        std::cerr << "manifest.json missing" << std::endl;
        return false;
    }
    if (!fs::exists(loc_dir / "index-v1.bin")) {
        std::cerr << "index-v1.bin missing" << std::endl;
        return false;
    }
    if (!fs::exists(loc_dir / "files-v1.bin")) {
        std::cerr << "files-v1.bin missing" << std::endl;
        return false;
    }
    if (!fs::exists(loc_dir / "lineidx-v1.bin")) {
        std::cerr << "lineidx-v1.bin missing" << std::endl;
        return false;
    }
    return true;
}

bool TestBuilderManifestContent() {
    fs::path root = "tests/fixtures/corpus_mixed_lang";
    loc::IndexBuilder::Options opts;
    opts.root_path = root.string();
    loc::IndexBuilder builder(opts);
    loc::BuildResult result = builder.BuildFull();
    if (!result.success) return false;

    fs::path manifest_path = root / ".LOC" / "manifest.json";
    std::ifstream ifs(manifest_path);
    if (!ifs) {
        std::cerr << "Cannot open manifest.json" << std::endl;
        return false;
    }
    std::string json((std::istreambuf_iterator<char>(ifs)),
                     std::istreambuf_iterator<char>());

    if (!JsonFieldIntGreater(json, "source_file_count", 0)) {
        std::cerr << "source_file_count not > 0" << std::endl;
        return false;
    }
    if (!JsonFieldEqualsString(json, "index_state", "ready")) {
        std::cerr << "index_state is not 'ready'" << std::endl;
        return false;
    }
    if (!JsonFieldIntEquals(json, "schema_version_major", 1)) {
        std::cerr << "schema_version_major != 1" << std::endl;
        return false;
    }
    return true;
}

bool TestBuilderEmptyDir() {
    fs::path tmp = CreateTempDir("empty_dir");
    loc::IndexBuilder::Options opts;
    opts.root_path = tmp.string();
    loc::IndexBuilder builder(opts);
    loc::BuildResult result = builder.BuildFull();

    if (!result.success) {
        std::cerr << "BuildFull on empty dir failed" << std::endl;
        return false;
    }
    if (result.manifest.source_file_count != 0) {
        std::cerr << "source_file_count != 0 for empty dir" << std::endl;
        return false;
    }
    return true;
}

// -------------------------------------------------------------------
// Roundtrip Tests
// -------------------------------------------------------------------

bool TestBuilderRoundtrip() {
    fs::path root = "tests/fixtures/corpus_mixed_lang";
    loc::IndexBuilder::Options opts;
    opts.root_path = root.string();
    loc::IndexBuilder builder(opts);
    loc::BuildResult result = builder.BuildFull();
    if (!result.success) return false;

    fs::path index_path = root / ".LOC" / "index-v1.bin";
    loc::ArenaAllocator arena(65536);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);
    if (loc::IndexSerializer::ReadIndex(index_path.string(), arena, index, pool) !=
        loc::LoadStatus::kOk) {
        std::cerr << "ReadIndex failed" << std::endl;
        return false;
    }
    if (!index.IsFinalized()) {
        std::cerr << "Index not finalized after read" << std::endl;
        return false;
    }

    auto find_sym = [&](const std::string& name) -> bool {
        loc::StringId sid = pool.Intern(name);
        loc::SymbolId sym = index.FindSymbol(sid);
        return sym != 0;
    };

    if (!find_sym("Add")) {
        std::cerr << "Roundtrip missing symbol: Add" << std::endl;
        return false;
    }
    if (!find_sym("calculate_sum")) {
        std::cerr << "Roundtrip missing symbol: calculate_sum" << std::endl;
        return false;
    }
    if (!find_sym("MathUtils")) {
        std::cerr << "Roundtrip missing symbol: MathUtils" << std::endl;
        return false;
    }
    return true;
}

// -------------------------------------------------------------------
// Main
// -------------------------------------------------------------------

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 2 Scanner and Builder Tests" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::endl;

    CleanupTestOutput();
    CleanupFixtureLoc();

    RUN_TEST(TestScannerMixedLang);
    RUN_TEST(TestScannerSymbolsCpp);
    RUN_TEST(TestScannerSymbolsPython);
    RUN_TEST(TestScannerLineStarts);
    RUN_TEST(TestScannerIgnoresDotLoc);
    RUN_TEST(TestScannerBinarySkip);

    RUN_TEST(TestBuilderFull);
    RUN_TEST(TestBuilderManifestContent);
    RUN_TEST(TestBuilderEmptyDir);

    RUN_TEST(TestBuilderRoundtrip);

    std::cout << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 2 Tests: " << g_passed << " passed, " << g_failed << " failed" << std::endl;
    std::cout << "========================================" << std::endl;

    CleanupTestOutput();
    CleanupFixtureLoc();

    return g_failed > 0 ? 1 : 0;
}
