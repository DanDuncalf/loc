#pragma once

#include <cstdint>
#include <string>
#include <optional>
#include <vector>

// Windows/CRT headers may define these as macros after standard includes.
// Undefine them so they can be used as enum class identifiers.
#ifdef none
#undef none
#endif
#ifdef stdout
#undef stdout
#endif

namespace loc {

enum class AgentCommand {
    query,
    ls,
    tree,
    check,
    complete,
    help,
    quit,
    outline,
    read,
    scope,
    index,
};

enum class ReadinessPolicy {
    build_if_missing,
    wait_for_ready,
    repair_if_needed,
    require_ready,
};

enum class VerificationPolicy {
    none,
    stat,
    file,
};

enum class OutputSink {
    stdout,
    file,
    http,
};

struct AgentQueryOptions {
    std::optional<std::string> kind;               // auto | symbol | text | file | function | variable | class
    std::optional<std::string> role;               // all | definition | assignment | read
    bool case_sensitive = false;
    std::optional<uint32_t> context_before;
    std::optional<uint32_t> context_after;
    std::optional<std::string> surrounding_code;   // none | function | class | block | auto
    std::optional<uint32_t> block_levels;
    bool dedupe_surrounding = false;
    std::optional<uint32_t> max_files_per_symbol;
    std::optional<uint32_t> max_positions_per_file;
    std::optional<uint32_t> max_tokens;
    std::optional<uint32_t> max_bytes;
};

struct AgentReadOptions {
    std::optional<uint32_t> lines_start;
    std::optional<uint32_t> lines_end;
    std::optional<uint64_t> bytes_start;
    std::optional<uint64_t> bytes_end;
    std::optional<uint32_t> max_tokens;
    std::optional<uint32_t> max_bytes;
};

struct AgentRequest {
    AgentCommand command = AgentCommand::help;
    std::vector<std::string> args;                 // DEPRECATED: positional arguments
    std::vector<std::string> terms;                // --term (repeatable)
    std::optional<std::string> terms_file;         // --terms-file
    bool json = false;

    // Common options shared by multiple commands
    std::optional<uint32_t> limit;
    std::optional<uint32_t> depth;
    std::optional<std::string> pattern;            // glob pattern
    std::optional<std::string> root;
    std::optional<std::string> path;               // --path for ls/tree
    std::optional<std::string> file;               // --file for read/outline
    std::optional<std::string> scope_id;           // --scope-id for scope
    std::optional<std::string> partial;            // --partial for complete

    // Command-specific option structs
    std::optional<AgentQueryOptions> query_options;
    std::optional<AgentReadOptions> read_options;  // used by read and scope

    // Policies and output sink
    ReadinessPolicy readiness_policy = ReadinessPolicy::wait_for_ready;
    VerificationPolicy verification_policy = VerificationPolicy::none;
    OutputSink output_sink = OutputSink::stdout;
    std::optional<std::string> output_target;      // path for file sink or URL for http sink

    // check command flags
    bool index_age = false;
    bool stats = false;
    bool service_status = false;

    // ls / tree / query output options
    bool dirs_only = false;
    bool files_only = false;  // also used by query for file-only results
    bool flat = false;

    // outline options
    bool symbols = false;
    bool signatures = false;

    // index options
    bool full = false;
    bool incremental = false;
    bool wait = false;

    // complete options
    std::optional<std::string> complete_kind;      // symbol | file | scope | auto
};

} // namespace loc
