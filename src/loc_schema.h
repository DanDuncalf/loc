#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace loc {

// -------------------------------------------------------------------
// Schema version
// -------------------------------------------------------------------
constexpr uint32_t kLocSchemaVersionMajor = 1;
constexpr uint32_t kLocSchemaVersionMinor = 0;

// -------------------------------------------------------------------
// Core ID types
// -------------------------------------------------------------------
using StringId = uint32_t;
using SymbolId = uint32_t;
using FileId = uint32_t;
using PositionId = uint32_t;
using ScopeId = uint32_t;

// -------------------------------------------------------------------
// Enums
// -------------------------------------------------------------------
enum class ExtractionMode : uint8_t {
  kParser = 0,
  kHeuristic = 1,
  kNone = 2,
};

enum class FileStatus : uint8_t {
  kIndexed = 0,
  kSkipped = 1,
  kParseFailed = 2,
  kBinary = 3,
  kOversize = 4,
};

enum class IndexState : uint8_t {
  kReady = 0,
  kBuilding = 1,
  kRepairing = 2,
  kPartial = 3,
  kDegraded = 4,
  kCorrupt = 5,
};

enum class ScopeKind : uint8_t {
  kFunction = 0,
  kClass = 1,
  kModule = 2,
  kBlock = 3,
};

// -------------------------------------------------------------------
// On-disk record structures (trivially copyable)
// -------------------------------------------------------------------

// String pool record (Section 6.2)
struct StringPoolEntry {
  uint32_t offset;
  uint32_t length;
  uint64_t hash64;
};
static_assert(sizeof(StringPoolEntry) == 16, "StringPoolEntry size mismatch");

// Symbol entry (Section 6.4)
struct SymbolEntry {
  SymbolId symbol_id;
  StringId string_id;
  uint32_t kind_mask;
  uint32_t first_posting_id;
  uint32_t posting_count;
};
static_assert(sizeof(SymbolEntry) == 20, "SymbolEntry size mismatch");

// Posting (symbol+file aggregate) (Section 6.5)
struct Posting {
  uint32_t posting_id;
  SymbolId symbol_id;
  FileId file_id;
  uint32_t occurrence_count;
  uint32_t positions_begin;
  uint32_t positions_count;
  uint32_t scope_refs_begin;
  uint32_t scope_refs_count;
};
static_assert(sizeof(Posting) == 32, "Posting size mismatch");

// Position (Section 6.5)
struct Position {
  uint32_t line;        // 1-based
  uint32_t character;   // 1-based UTF-8 character index in line
  uint64_t byte_offset; // file-absolute
};
static_assert(sizeof(Position) == 16, "Position size mismatch");

// Scope reference (Section 6.5)
struct ScopeRef {
  ScopeId scope_id;
  uint32_t first_line;
  uint32_t last_line;
  ScopeKind scope_kind;
};
static_assert(sizeof(ScopeRef) == 16, "ScopeRef size mismatch");

// File table entry (Section 6.6)
struct FileEntry {
  FileId file_id;
  uint32_t uri_offset;
  uint32_t uri_length;
  uint64_t size_bytes;
  uint64_t mtime_ns;
  uint64_t content_hash64;
  uint32_t language_id;
  ExtractionMode extraction_mode;
  FileStatus file_status;
  uint8_t pad[2];          // explicit padding for alignment
  uint32_t last_index_generation;
  uint32_t parse_error_count;
};
static_assert(sizeof(FileEntry) == 56, "FileEntry size mismatch");

// Line index table entry (Section 6.7)
struct LineIndexEntry {
  uint32_t line_starts_begin;
  uint32_t line_count;
};
static_assert(sizeof(LineIndexEntry) == 8, "LineIndexEntry size mismatch");

// -------------------------------------------------------------------
// Manifest constants and summary (Section 5.1)
// -------------------------------------------------------------------
constexpr char kManifestFileName[] = "manifest.json";
constexpr char kIndexFileName[] = "index-v1.bin";
constexpr char kFilesFileName[] = "files-v1.bin";
constexpr char kLineIdxFileName[] = "lineidx-v1.bin";

// Per-language extraction mode summary entry.
struct LanguageExtractionSummary {
  uint32_t language_id;
  ExtractionMode mode;
  uint32_t file_count;
};

// Skipped-file reason counter.
struct SkippedReasonCounter {
  FileStatus reason;
  uint32_t count;
};

// ManifestSummary captures the fields described in Section 5.1.
// Not trivially copyable because it contains std::string/std::vector members.
struct ManifestSummary {
  uint32_t schema_version_major = kLocSchemaVersionMajor;
  uint32_t schema_version_minor = kLocSchemaVersionMinor;

  uint64_t index_build_time_ns = 0;
  uint64_t index_generation = 0;
  uint64_t root_fingerprint = 0;
  std::string root_uri;
  std::string extraction_profile;
  std::vector<LanguageExtractionSummary> language_summaries;
  std::string generator_version;

  // Checksum references for the binary snapshot files.
  uint64_t index_checksum = 0;
  uint64_t files_checksum = 0;
  uint64_t lineidx_checksum = 0;

  uint64_t last_full_scan_time_ns = 0;
  uint64_t last_incremental_scan_time_ns = 0;

  IndexState index_state = IndexState::kBuilding;
  IndexState watcher_health_state = IndexState::kBuilding;

  uint32_t dirty_path_count_estimate = 0;
  uint32_t source_file_count = 0;
  uint32_t skipped_file_count = 0;
  std::vector<SkippedReasonCounter> skipped_reason_counters;
};

} // namespace loc
