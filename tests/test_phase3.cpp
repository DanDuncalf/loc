// Phase 3 Agent Mode CLI and Query Engine Unit Tests
// Compile with: cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase3.exe tests\test_phase3.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp

#include <iostream>
#include <sstream>
#include <vector>
#include <string>
#include <filesystem>
#include <fstream>
#include <cassert>
#include <algorithm>

#include "../src/loc_agent.h"
#include "../src/loc_cli_contract.h"

namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

#define RUN_TEST(name) \
    do { \
        bool ok = name(); \
        std::cout << (ok ? "PASS" : "FAIL") << ": " #name << std::endl; \
        if (ok) ++g_passed; else ++g_failed; \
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

bool ParseFromVector(const std::vector<std::string>& args, loc::AgentRequest& request) {
    std::vector<std::string> storage = args;
    std::vector<char*> argv;
    for (auto& s : storage) {
        argv.push_back(s.data());
    }
    return loc::ParseAgentRequest(static_cast<int>(argv.size()), argv.data(), request);
}

struct OutputCapture {
    std::streambuf* old_cout;
    std::streambuf* old_cerr;
    std::ostringstream oss;
    OutputCapture() {
        old_cout = std::cout.rdbuf();
        old_cerr = std::cerr.rdbuf();
        std::cout.rdbuf(oss.rdbuf());
        std::cerr.rdbuf(oss.rdbuf());
    }
    ~OutputCapture() {
        std::cout.rdbuf(old_cout);
        std::cerr.rdbuf(old_cerr);
    }
    std::string str() const { return oss.str(); }
};

// -------------------------------------------------------------------
// CLI Parsing Tests
// -------------------------------------------------------------------

bool TestParseQuery() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "Add", "--kind", "symbol", "--json",
        "tests/fixtures/corpus_mixed_lang"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::query) return false;
    if (request.args.empty() || request.args[0] != "Add") return false;
    if (!request.json) return false;
    if (!request.query_options.has_value()) return false;
    if (!request.query_options->kind.has_value() || request.query_options->kind.value() != "symbol") return false;
    return true;
}

bool TestParseLs() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:ls", "src", "--depth", "2", "--pattern", "*.cpp", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::ls) return false;
    if (request.args.empty() || request.args[0] != "src") return false;
    if (!request.depth.has_value() || request.depth.value() != 2) return false;
    if (!request.pattern.has_value() || request.pattern.value() != "*.cpp") return false;
    return true;
}

bool TestParseRead() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:read", "src/math.cpp", "--lines", "1:10", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::read) return false;
    if (request.args.empty() || request.args[0] != "src/math.cpp") return false;
    if (!request.read_options.has_value()) return false;
    if (!request.read_options->lines_start.has_value() || request.read_options->lines_start.value() != 1) return false;
    if (!request.read_options->lines_end.has_value() || request.read_options->lines_end.value() != 10) return false;
    return true;
}

bool TestParseCheck() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:check", ".", "--stats", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::check) return false;
    if (!request.stats) return false;
    return true;
}

bool TestParseHelp() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:help"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::help) return false;
    return true;
}

bool TestParseInvalidFlag() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "Foo", "--invalid-flag"
    }, request);
    if (parsed) return false;
    return true;
}

// -------------------------------------------------------------------
// Command Execution Tests
// -------------------------------------------------------------------

bool TestQuerySymbolJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.args = {"Add"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"begin\"") == std::string::npos) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    if (output.find("\"symbol\":\"Add\"") == std::string::npos) return false;
    if (output.find("\"type\":\"end\"") == std::string::npos) return false;
    return true;
}

bool TestQuerySymbolCompact() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.args = {"Add"};
    request.json = false;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("Add") == std::string::npos) return false;
    // Verify a file path appears (e.g., math.cpp)
    if (output.find("math.cpp") == std::string::npos) return false;
    return true;
}

bool TestLsJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::ls;
    request.args = {"src"};
    request.json = true;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    // Expect JSON array or object containing file paths
    if (output.find("math.cpp") == std::string::npos) return false;
    return true;
}

bool TestReadJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::read;
    request.args = {"src/math.cpp"};
    request.json = true;
    request.read_options = loc::AgentReadOptions{};
    request.read_options->lines_start = 1;
    request.read_options->lines_end = 5;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"content\"") == std::string::npos) return false;
    if (output.find("\"hash\"") == std::string::npos) return false;
    return true;
}

bool TestCheckJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::check;
    request.json = true;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"index_state\"") == std::string::npos) return false;
    return true;
}

bool TestHelp() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::help;

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.empty()) return false;
    // Help text should mention something help-related
    if (output.find("help") == std::string::npos && output.find("usage") == std::string::npos) return false;
    return true;
}

// -------------------------------------------------------------------
// Integration Tests
// -------------------------------------------------------------------

bool TestQueryMissingIndex() {
    fs::path tmp = GetTestOutputDir() / "missing_index";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.args = {"Foo"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = tmp.string();

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    // We expect an error message containing index_missing
    if (output.find("index_missing") == std::string::npos) return false;
    return true;
}

bool TestIndexThenQuery() {
    fs::path tmp = GetTestOutputDir() / "index_then_query";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    {
        std::ofstream f(tmp / "test.cpp");
        f << "void foo() {}\n";
    }

    // Index the directory
    loc::AgentRequest idx_req;
    idx_req.command = loc::AgentCommand::index;
    idx_req.root = tmp.string();

    {
        OutputCapture capture;
        int code = loc::ExecuteAgentRequest(idx_req);
        // Allow non-zero if index already exists or other benign issue
        (void)code;
    }

    // Query for the symbol
    loc::AgentRequest q_req;
    q_req.command = loc::AgentCommand::query;
    q_req.args = {"foo"};
    q_req.json = true;
    q_req.query_options = loc::AgentQueryOptions{};
    q_req.query_options->kind = "symbol";
    q_req.root = tmp.string();

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(q_req);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    if (output.find("foo") == std::string::npos) return false;
    return true;
}

// -------------------------------------------------------------------
// Main
// -------------------------------------------------------------------

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 3 Agent Mode Tests" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::endl;

    CleanupTestOutput();

    RUN_TEST(TestParseQuery);
    RUN_TEST(TestParseLs);
    RUN_TEST(TestParseRead);
    RUN_TEST(TestParseCheck);
    RUN_TEST(TestParseHelp);
    RUN_TEST(TestParseInvalidFlag);

    RUN_TEST(TestQuerySymbolJson);
    RUN_TEST(TestQuerySymbolCompact);
    RUN_TEST(TestLsJson);
    RUN_TEST(TestReadJson);
    RUN_TEST(TestCheckJson);
    RUN_TEST(TestHelp);

    RUN_TEST(TestQueryMissingIndex);
    RUN_TEST(TestIndexThenQuery);

    std::cout << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 3 Tests: " << g_passed << " passed, " << g_failed << " failed" << std::endl;
    std::cout << "========================================" << std::endl;

    CleanupTestOutput();

    return g_failed > 0 ? 1 : 0;
}
