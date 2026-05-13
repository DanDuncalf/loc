// LOC Phase 0 contract freeze.
//
// Narrative source of truth lives in LOC_SPEC.md, NCD_ALIGNMENT.md,
// AGENTS.md, and AGENTS_FORTOOL.md. This header pins the locked
// numeric and string constants so every implementation lane and every
// test fixture references identical values. Changing anything here is
// a contract change and must update LOC_SPEC.md plus the JSON schemas
// under schemas/ in the same commit.

#ifndef LOC_FORMAT_CONSTANTS_H_
#define LOC_FORMAT_CONSTANTS_H_

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace loc {

// ---------------------------------------------------------------------------
// .LOC directory layout (LOC_SPEC.md s5)
// ---------------------------------------------------------------------------

inline constexpr const char* kLocDirName               = ".LOC";
inline constexpr const char* kManifestFileName         = "manifest.json";
inline constexpr const char* kIndexFileName            = "index-v1.bin";
inline constexpr const char* kFilesFileName            = "files-v1.bin";
inline constexpr const char* kLineIdxFileName          = "lineidx-v1.bin";
inline constexpr const char* kServiceDirName           = "service";
inline constexpr const char* kServiceLockFileName      = "lock";
inline constexpr const char* kServiceEndpointFileName  = "endpoint.txt";
inline constexpr const char* kServiceMetricsFileName   = "metrics.json";
inline constexpr const char* kLogsDirName              = "logs";
inline constexpr const char* kServiceLogFileName       = "loc-service.log";

// ---------------------------------------------------------------------------
// Binary artifact magic tags and format versions
//
// The four bytes are written verbatim at file offset 0 of each binary
// artifact. A major version bump is incompatible-read; a minor bump is
// additive-only. Loaders must reject any file whose magic does not match
// or whose major version exceeds the loader's supported major.
// ---------------------------------------------------------------------------

// Actual on-disk magic values (uint32_t little-endian in memory).
// These must not change without a format version bump.
inline constexpr uint32_t kIndexMagicValue   = 0x49434F4C;  // "LOCI"
inline constexpr uint32_t kFilesMagicValue   = 0x46494C45;  // "ELIF" ('FILE' LE)
inline constexpr uint32_t kLineIdxMagicValue = 0x4C494E45;  // "ENIL" ('LINE' LE)

inline constexpr std::uint16_t kIndexFormatMajor   = 1;
inline constexpr std::uint16_t kIndexFormatMinor   = 0;
inline constexpr std::uint16_t kFilesFormatMajor   = 1;
inline constexpr std::uint16_t kFilesFormatMinor   = 0;
inline constexpr std::uint16_t kLineIdxFormatMajor = 1;
inline constexpr std::uint16_t kLineIdxFormatMinor = 0;

// manifest.json schema_version field
inline constexpr int kManifestSchemaVersion = 1;

// ---------------------------------------------------------------------------
// Core ID widths (LOC_SPEC.md s6.1)
// ---------------------------------------------------------------------------

using StringId   = std::uint32_t;
using SymbolId   = std::uint32_t;
using FileId     = std::uint32_t;
using PositionId = std::uint32_t;
using ScopeId    = std::uint32_t;

inline constexpr StringId   kInvalidStringId   = 0;
inline constexpr SymbolId   kInvalidSymbolId   = 0;
inline constexpr FileId     kInvalidFileId     = 0;
inline constexpr PositionId kInvalidPositionId = 0;
inline constexpr ScopeId    kInvalidScopeId    = 0;

// Hash widths used in pool entries and content_hash64 fields
inline constexpr int kHash64Bits = 64;

// ---------------------------------------------------------------------------
// Hard bounds (security and robustness, LOC_SPEC.md s16)
// Loaders, scanners, and IPC handlers MUST reject inputs exceeding these.
// ---------------------------------------------------------------------------

inline constexpr std::uint64_t kMaxIndexedFileBytes  = 64ull * 1024 * 1024; // 64 MiB
inline constexpr std::uint32_t kMaxIndexedLineBytes  = 1u  << 20;           // 1 MiB per line
inline constexpr std::uint32_t kMaxSymbolByteLength  = 4096;                // single symbol text
inline constexpr std::size_t   kIpcMaxRequestBytes   = 1u  << 20;           // 1 MiB
inline constexpr std::size_t   kIpcMaxResponseBytes  = 16u << 20;           // 16 MiB chunked stream cap

// ---------------------------------------------------------------------------
// Default agent truncation knobs (LOC_SPEC.md s9.1)
// ---------------------------------------------------------------------------

inline constexpr std::uint32_t kDefaultMaxFilesPerSymbol   = 100;
inline constexpr std::uint32_t kDefaultMaxPositionsPerFile = 1000;
inline constexpr std::uint32_t kDefaultMaxTokens           = 1200;
inline constexpr std::uint32_t kDefaultContextBefore       = 0;
inline constexpr std::uint32_t kDefaultContextAfter        = 0;

// ---------------------------------------------------------------------------
// Latency SLO targets (LOC_SPEC.md s14.1) -- microseconds
// ---------------------------------------------------------------------------

inline constexpr std::uint32_t kSloHotLookupP50Us    = 50;
inline constexpr std::uint32_t kSloHotLookupP95Us    = 200;
inline constexpr std::uint32_t kSloIpcRoundTripP50Us = 250;
inline constexpr std::uint32_t kSloIpcRoundTripP95Us = 1500;

// ---------------------------------------------------------------------------
// Watcher debounce window (LOC_SPEC.md s13.3) -- milliseconds
// ---------------------------------------------------------------------------

inline constexpr std::uint32_t kWatcherDebounceMinMs = 100;
inline constexpr std::uint32_t kWatcherDebounceMaxMs = 300;

// ---------------------------------------------------------------------------
// IPC protocol (LOC_SPEC.md s11)
// ---------------------------------------------------------------------------

inline constexpr std::string_view kIpcProtocolVersion         = "1";
inline constexpr std::string_view kIpcTransportLinuxName      = "unix-domain-socket";
inline constexpr std::string_view kIpcTransportWindowsName    = "named-pipe";
inline constexpr std::string_view kIpcWindowsPipePrefix       = "\\\\.\\pipe\\loc_";
inline constexpr std::string_view kIpcLinuxSocketPrefix       = "/tmp/loc-service-";

// ---------------------------------------------------------------------------
// Readiness state ids (LOC_SPEC.md s5.2)
// ---------------------------------------------------------------------------

namespace readiness {
inline constexpr std::string_view kMissing   = "missing";
inline constexpr std::string_view kBuilding  = "building";
inline constexpr std::string_view kReady     = "ready";
inline constexpr std::string_view kRepairing = "repairing";
inline constexpr std::string_view kPartial   = "partial";
inline constexpr std::string_view kDegraded  = "degraded";
inline constexpr std::string_view kCorrupt   = "corrupt";
} // namespace readiness

// ---------------------------------------------------------------------------
// Watcher health states (LOC_SPEC.md s5.1, s13)
// ---------------------------------------------------------------------------

namespace watcher_state {
inline constexpr std::string_view kHealthy  = "healthy";
inline constexpr std::string_view kBacklog  = "backlog";
inline constexpr std::string_view kOverflow = "overflow";
inline constexpr std::string_view kStopped  = "stopped";
inline constexpr std::string_view kDisabled = "disabled";
} // namespace watcher_state

// ---------------------------------------------------------------------------
// Agent NDJSON message types (LOC_SPEC.md s9.2)
// ---------------------------------------------------------------------------

namespace msg {
inline constexpr std::string_view kBegin   = "begin";
inline constexpr std::string_view kWarning = "warning";
inline constexpr std::string_view kResult  = "result";
inline constexpr std::string_view kEnd     = "end";
inline constexpr std::string_view kError   = "error";
} // namespace msg

// ---------------------------------------------------------------------------
// Required warning codes (LOC_SPEC.md s9.2)
// ---------------------------------------------------------------------------

namespace warning_code {
inline constexpr std::string_view kIndexPartial       = "index_partial";
inline constexpr std::string_view kIndexDegraded      = "index_degraded";
inline constexpr std::string_view kIndexRepairing     = "index_repairing";
inline constexpr std::string_view kResultsTruncated   = "results_truncated";
inline constexpr std::string_view kVerificationFailed = "verification_failed";
} // namespace warning_code

// ---------------------------------------------------------------------------
// Standard query error codes (LOC_SPEC.md s10.3)
// ---------------------------------------------------------------------------

namespace error_code {
inline constexpr std::string_view kIndexMissing            = "index_missing";
inline constexpr std::string_view kIndexNotReady           = "index_not_ready";
inline constexpr std::string_view kIndexCorrupt            = "index_corrupt";
inline constexpr std::string_view kRepairRequired          = "repair_required";
inline constexpr std::string_view kRepairTimeout           = "repair_timeout";
inline constexpr std::string_view kProtocolVersionMismatch = "protocol_version_mismatch";
inline constexpr std::string_view kVerificationFailedHard  = "verification_failed_hard";
inline constexpr std::string_view kInvalidSymbolRequest    = "invalid_symbol_request";
inline constexpr std::string_view kInvalidReadRequest      = "invalid_read_request";
} // namespace error_code

// ---------------------------------------------------------------------------
// Readiness policy values (LOC_SPEC.md s9.1)
// ---------------------------------------------------------------------------

namespace policy {
inline constexpr std::string_view kBuildIfMissing = "build_if_missing";
inline constexpr std::string_view kWaitForReady   = "wait_for_ready";
inline constexpr std::string_view kRepairIfNeeded = "repair_if_needed";
inline constexpr std::string_view kRequireReady   = "require_ready";
} // namespace policy

namespace verify {
inline constexpr std::string_view kNone = "none";
inline constexpr std::string_view kStat = "stat";
inline constexpr std::string_view kFile = "file";
} // namespace verify

namespace verification_state {
inline constexpr std::string_view kStatOk    = "stat_ok";
inline constexpr std::string_view kFileOk    = "file_ok";
inline constexpr std::string_view kStale     = "stale";
inline constexpr std::string_view kMissing   = "missing";
inline constexpr std::string_view kUnchecked = "unchecked";
} // namespace verification_state

// ---------------------------------------------------------------------------
// Extraction tier and content source (LOC_SPEC.md s1.4, s9.2)
// ---------------------------------------------------------------------------

namespace extraction {
inline constexpr std::string_view kParser    = "parser";
inline constexpr std::string_view kHeuristic = "heuristic";
inline constexpr std::string_view kNone      = "none";
} // namespace extraction

namespace content_source {
inline constexpr std::string_view kIndexMetadata = "index_metadata";
inline constexpr std::string_view kLiveRead      = "live_read";
inline constexpr std::string_view kExactText     = "exact_text";
} // namespace content_source

// ---------------------------------------------------------------------------
// File and scope kinds (LOC_SPEC.md s6.5, s6.6)
// ---------------------------------------------------------------------------

namespace file_status {
inline constexpr std::string_view kIndexed     = "indexed";
inline constexpr std::string_view kSkipped     = "skipped";
inline constexpr std::string_view kParseFailed = "parse_failed";
inline constexpr std::string_view kBinary      = "binary";
inline constexpr std::string_view kOversize    = "oversize";
} // namespace file_status

namespace scope_kind {
inline constexpr std::string_view kFunction = "function";
inline constexpr std::string_view kClass    = "class";
inline constexpr std::string_view kModule   = "module";
inline constexpr std::string_view kBlock    = "block";
} // namespace scope_kind

namespace symbol_kind {
inline constexpr std::string_view kFunction = "function";
inline constexpr std::string_view kVariable = "variable";
inline constexpr std::string_view kClass    = "class";
inline constexpr std::string_view kOther    = "other";

inline constexpr std::uint32_t kKindMaskFunction = 1u << 0;
inline constexpr std::uint32_t kKindMaskVariable = 1u << 1;
inline constexpr std::uint32_t kKindMaskClass    = 1u << 2;
inline constexpr std::uint32_t kKindMaskOther    = 1u << 3;
} // namespace symbol_kind

// ---------------------------------------------------------------------------
// Canonical agent-mode command names (NCD_ALIGNMENT.md, AGENTS.md)
// ---------------------------------------------------------------------------

namespace agent_command {
inline constexpr std::string_view kQuery    = "query";
inline constexpr std::string_view kLs       = "ls";
inline constexpr std::string_view kTree     = "tree";
inline constexpr std::string_view kOutline  = "outline";
inline constexpr std::string_view kRead     = "read";
inline constexpr std::string_view kScope    = "scope";
inline constexpr std::string_view kIndex    = "index";
inline constexpr std::string_view kCheck    = "check";
inline constexpr std::string_view kComplete = "complete";
inline constexpr std::string_view kQuit     = "quit";
inline constexpr std::string_view kHelp     = "help";
} // namespace agent_command

inline constexpr std::string_view kAgentSwitchPrefix = "--agent:";

// Query kinds for --agent:query --kind ...
namespace query_kind {
inline constexpr std::string_view kSymbol = "symbol";
inline constexpr std::string_view kText   = "text";
inline constexpr std::string_view kFile   = "file";
inline constexpr std::string_view kAuto   = "auto";
} // namespace query_kind

// Surrounding-code modes (LOC_SPEC.md s9, s10.1.2)
namespace surrounding_code {
inline constexpr std::string_view kNone     = "none";
inline constexpr std::string_view kFunction = "function";
inline constexpr std::string_view kClass    = "class";
inline constexpr std::string_view kAuto     = "auto";
} // namespace surrounding_code

// ---------------------------------------------------------------------------
// scope_id canonical encoding
//
// Format: "scope:<file_id>:<start_line>:<end_line>"
// All fields are decimal ASCII. file_id matches the manifest's stable
// per-snapshot file_id; start_line and end_line are 1-based inclusive.
// Implementations MUST emit and parse this exact form.
// ---------------------------------------------------------------------------

inline constexpr std::string_view kScopeIdPrefix    = "scope:";
inline constexpr std::string_view kScopeIdSeparator = ":";

} // namespace loc

#endif // LOC_FORMAT_CONSTANTS_H_
