#pragma once

#include <string>
#include <vector>
#include <map>
#include <optional>
#include <cstdint>

namespace loc {

constexpr const char* kProtocolVersion = "1";

enum class MessageType {
    begin,
    warning,
    result,
    end,
    error
};

enum class WarningCode {
    index_partial,
    index_degraded,
    index_repairing,
    results_truncated,
    verification_failed
};

enum class ErrorCode {
    index_missing,
    index_not_ready,
    index_corrupt,
    repair_required,
    repair_timeout,
    protocol_version_mismatch,
    verification_failed_hard,
    invalid_symbol_request,
    invalid_read_request
};

enum class ServiceMode {
    direct,
    service
};

struct Position {
    int32_t line = 0;
    int32_t character = 0;
    int32_t byte_offset = 0;
};

struct SurroundingBlock {
    std::string scope_kind;
    std::string scope_name;
    int32_t start_line = 0;
    int32_t end_line = 0;
    std::string content;
    bool deduped = false;
    std::string scope_hash;
};

struct FileResult {
    std::string uri;
    std::string file_id;
    std::string language;
    std::string extraction_mode;
    std::string file_status;
    uint32_t occurrence_count = 0;
    std::vector<Position> positions;
    std::vector<SurroundingBlock> surrounding;
};

struct Timing {
    int64_t lookup_us = 0;
    int64_t format_us = 0;
    int64_t total_us = 0;
};

struct SourceInfo {
    std::string snapshot_path;
    std::string build_time;
    std::string last_incremental_scan;
    std::map<std::string, std::string> language_summary;
};

struct BeginMessage {
    MessageType type = MessageType::begin;
    std::string request_id;
    std::string root;
    uint64_t index_generation = 0;
    std::string index_state;
    std::string watcher_state;
    std::string readiness_policy;
    ServiceMode service_mode = ServiceMode::direct;
    SourceInfo source;
};

struct ResultMessage {
    MessageType type = MessageType::result;
    std::string request_id;
    std::string symbol;
    bool symbol_found = false;
    uint32_t symbol_kind_mask = 0;
    bool truncated = false;
    std::vector<FileResult> files;
};

struct WarningMessage {
    MessageType type = MessageType::warning;
    std::string request_id;
    WarningCode code;
    std::string message;
    std::optional<std::string> impact;
};

struct EndMessage {
    MessageType type = MessageType::end;
    std::string request_id;
    uint32_t symbol_count = 0;
    uint32_t result_count = 0;
    uint32_t warning_count = 0;
    Timing timing;
};

struct ErrorMessage {
    MessageType type = MessageType::error;
    ErrorCode code;
    std::string message;
    std::string request_id;
    std::optional<std::string> details;
};

struct ServiceRequest {
    std::string version = kProtocolVersion;
    std::string request_id;
    std::string command;
    std::string payload;
};

using LanguageSummary = std::map<std::string, std::string>;

} // namespace loc
