// Phase 3 Agent Mode CLI and Query Engine Unit Tests
// Compile with: cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase3.exe tests\test_phase3.cpp tests\test_util.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp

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
#include "test_util.h"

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
        "loc", "--agent:query", "--term", "Add", "--root",
        "tests/fixtures/corpus_mixed_lang", "--kind", "symbol", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::query) return false;
    if (request.terms.empty() || request.terms[0] != "Add") return false;
    if (!request.json) return false;
    if (!request.query_options.has_value()) return false;
    if (!request.query_options->kind.has_value() || request.query_options->kind.value() != "symbol") return false;
    return true;
}

bool TestParseLs() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:ls", "--root", "tests/fixtures/corpus_mixed_lang",
        "--path", "src", "--depth", "2", "--pattern", "*.cpp", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::ls) return false;
    if (!request.path.has_value() || request.path.value() != "src") return false;
    if (!request.depth.has_value() || request.depth.value() != 2) return false;
    if (!request.pattern.has_value() || request.pattern.value() != "*.cpp") return false;
    return true;
}

bool TestParseRead() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:read", "--root", "tests/fixtures/corpus_mixed_lang",
        "--file", "src/math.cpp", "--lines", "1:10", "--json"
    }, request);
    if (!parsed) return false;
    if (request.command != loc::AgentCommand::read) return false;
    if (!request.file.has_value() || request.file.value() != "src/math.cpp") return false;
    if (!request.read_options.has_value()) return false;
    if (!request.read_options->lines_start.has_value() || request.read_options->lines_start.value() != 1) return false;
    if (!request.read_options->lines_end.has_value() || request.read_options->lines_end.value() != 10) return false;
    return true;
}

bool TestParseCheck() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:check", "--root", ".", "--stats", "--json"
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
        "loc", "--agent:query", "--term", "Foo", "--invalid-flag"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsPositionalTerm() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "Add", "--root", "."
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsPositionalRoot() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "."
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsMissingRoot() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsPositionalFile() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:read", "--root", ".", "src/math.cpp"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseMultipleTerms() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "A", "--term", "B", "--root", "."
    }, request);
    if (!parsed) return false;
    if (request.terms.size() != 2) return false;
    if (request.terms[0] != "A" || request.terms[1] != "B") return false;
    return true;
}

bool TestParsePathContainment() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:read", "--root", ".", "--file", "../outside.txt"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseLsWithPath() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:ls", "--root", ".", "--path", "src"
    }, request);
    if (!parsed) return false;
    if (!request.path.has_value() || request.path.value() != "src") return false;
    return true;
}

bool TestParseRejectsInvalidKind() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".",
        "--kind", "nonsense"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsInvalidRole() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".",
        "--role", "nonsense"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsInvalidScopeMode() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".",
        "--scope", "nonsense"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsInvalidReadinessPolicy() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".",
        "--readiness", "nonsense"
    }, request);
    if (parsed) return false;
    return true;
}

bool TestParseRejectsInvalidVerificationPolicy() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".",
        "--verify-live", "nonsense"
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
    request.terms = {"Add"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"begin\"") == std::string::npos) return false;
    if (output.find("\"request_id\"") == std::string::npos) return false;
    if (output.find("\"readiness_policy\"") == std::string::npos) return false;
    if (output.find("\"verification_policy\"") == std::string::npos) return false;
    if (output.find("\"service_mode\":\"direct\"") == std::string::npos) return false;
    if (output.find("\"content_source\":\"indexed\"") == std::string::npos) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    if (output.find("\"symbol\":\"Add\"") == std::string::npos) return false;
    if (output.find("\"extraction_mode\":\"indexed\"") == std::string::npos) return false;
    if (output.find("\"file_status\"") == std::string::npos) return false;
    if (output.find("\"type\":\"end\"") == std::string::npos) return false;
    return true;
}

bool TestQuerySymbolCompact() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = false;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("Add") == std::string::npos) return false;
    if (output.find("math.cpp") == std::string::npos) return false;
    return true;
}

bool TestLsJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::ls;
    request.path = "src";
    request.json = true;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("math.cpp") == std::string::npos) return false;
    return true;
}

bool TestReadJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::read;
    request.file = "src/math.cpp";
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
    request.terms = {"Foo"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = tmp.string();

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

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
        (void)code;
    }

    // Query for the symbol
    loc::AgentRequest q_req;
    q_req.command = loc::AgentCommand::query;
    q_req.terms = {"foo"};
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

bool TestQueryTextKind() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "text";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"begin\"") == std::string::npos) return false;
    if (output.find("\"content_source\":\"live_scan\"") == std::string::npos) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    if (output.find("\"extraction_mode\":\"live_scan\"") == std::string::npos) return false;
    if (output.find("\"file_status\":\"live\"") == std::string::npos) return false;
    return true;
}

bool TestOutlineStrictFile() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::outline;
    request.file = "src/math.cpp";
    request.json = true;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"outline\"") == std::string::npos) return false;
    return true;
}

bool TestCompleteStrictPartial() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::complete;
    request.partial = "ma";
    request.json = true;
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    return true;
}

bool TestParseQueryFilesOnly() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".", "--files"
    }, request);
    if (!parsed) return false;
    if (!request.files_only) return false;
    return true;
}

bool TestParseQueryContext() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".", "--context", "3"
    }, request);
    if (!parsed) return false;
    if (!request.query_options.has_value()) return false;
    if (!request.query_options->context_before.has_value() || request.query_options->context_before.value() != 3) return false;
    if (!request.query_options->context_after.has_value() || request.query_options->context_after.value() != 3) return false;
    return true;
}

bool TestParseQueryContextDefault() {
    loc::AgentRequest request;
    bool parsed = ParseFromVector({
        "loc", "--agent:query", "--term", "Add", "--root", ".", "--context"
    }, request);
    if (!parsed) return false;
    if (!request.query_options.has_value()) return false;
    if (!request.query_options->context_before.has_value() || request.query_options->context_before.value() != 2) return false;
    if (!request.query_options->context_after.has_value() || request.query_options->context_after.value() != 2) return false;
    return true;
}

bool TestQueryFilesOnlyJson() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = true;
    request.files_only = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"type\":\"result\"") == std::string::npos) return false;
    if (output.find("\"symbol\":\"Add\"") == std::string::npos) return false;
    if (output.find("\"positions\"") != std::string::npos) return false;
    if (output.find("\"occurrence_count\"") == std::string::npos) return false;
    if (output.find("\"uri\"") == std::string::npos) return false;
    return true;
}

bool TestQueryFilesOnlyCompact() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = false;
    request.files_only = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "symbol";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("math.cpp") == std::string::npos) return false;
    if (output.find(":Add") != std::string::npos) return false; // no position lines
    return true;
}

bool TestQueryKindFunction() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "function";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"symbol_found\":true") == std::string::npos) return false;
    if (output.find("\"symbol_kind_mask\":") == std::string::npos) return false;
    if (output.find("\"function\"") == std::string::npos) return false;
    return true;
}

bool TestQueryKindClass() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"MathUtils"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "class";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"symbol_found\":true") == std::string::npos) return false;
    if (output.find("\"class\"") == std::string::npos) return false;
    return true;
}

bool TestQueryKindVariable() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"result"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "variable";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"symbol_found\":true") == std::string::npos) return false;
    if (output.find("\"variable\"") == std::string::npos) return false;
    return true;
}

bool TestQueryKindMismatch() {
    loc::AgentRequest request;
    request.command = loc::AgentCommand::query;
    request.terms = {"Add"};
    request.json = true;
    request.query_options = loc::AgentQueryOptions{};
    request.query_options->kind = "class";
    request.root = "tests/fixtures/corpus_mixed_lang";

    OutputCapture capture;
    int code = loc::ExecuteAgentRequest(request);
    std::string output = capture.str();

    if (code != 0) return false;
    if (output.find("\"symbol_found\":false") == std::string::npos) return false;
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

    // Ensure fixture index is built before tests that depend on it.
    if (!loc_test::BuildFixtureIndex("tests/fixtures/corpus_mixed_lang")) {
        std::cerr << "FAIL: BuildFixtureIndex failed" << std::endl;
        return 1;
    }

    RUN_TEST(TestParseQuery);
    RUN_TEST(TestParseLs);
    RUN_TEST(TestParseRead);
    RUN_TEST(TestParseCheck);
    RUN_TEST(TestParseHelp);
    RUN_TEST(TestParseInvalidFlag);
    RUN_TEST(TestParseRejectsPositionalTerm);
    RUN_TEST(TestParseRejectsPositionalRoot);
    RUN_TEST(TestParseRejectsMissingRoot);
    RUN_TEST(TestParseRejectsPositionalFile);
    RUN_TEST(TestParseMultipleTerms);
    RUN_TEST(TestParsePathContainment);
    RUN_TEST(TestParseLsWithPath);
    RUN_TEST(TestParseRejectsInvalidKind);
    RUN_TEST(TestParseRejectsInvalidRole);
    RUN_TEST(TestParseRejectsInvalidScopeMode);
    RUN_TEST(TestParseRejectsInvalidReadinessPolicy);
    RUN_TEST(TestParseRejectsInvalidVerificationPolicy);
    RUN_TEST(TestParseQueryFilesOnly);
    RUN_TEST(TestParseQueryContext);
    RUN_TEST(TestParseQueryContextDefault);

    RUN_TEST(TestQuerySymbolJson);
    RUN_TEST(TestQuerySymbolCompact);
    RUN_TEST(TestLsJson);
    RUN_TEST(TestReadJson);
    RUN_TEST(TestCheckJson);
    RUN_TEST(TestHelp);

    RUN_TEST(TestQueryMissingIndex);
    RUN_TEST(TestIndexThenQuery);
    RUN_TEST(TestQueryTextKind);
    RUN_TEST(TestOutlineStrictFile);
    RUN_TEST(TestCompleteStrictPartial);

    RUN_TEST(TestQueryFilesOnlyJson);
    RUN_TEST(TestQueryFilesOnlyCompact);
    RUN_TEST(TestQueryKindFunction);
    RUN_TEST(TestQueryKindClass);
    RUN_TEST(TestQueryKindVariable);
    RUN_TEST(TestQueryKindMismatch);

    std::cout << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 3 Tests: " << g_passed << " passed, " << g_failed << " failed" << std::endl;
    std::cout << "========================================" << std::endl;

    loc_test::RemoveFixtureIndex("tests/fixtures/corpus_mixed_lang");
    CleanupTestOutput();

    return g_failed > 0 ? 1 : 0;
}
