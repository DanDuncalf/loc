#include "loc_builder.h"

#include "loc/format_constants.h"
#include "loc_arena.h"
#include "loc_index.h"
#include "loc_manifest.h"
#include "loc_persist.h"
#include "loc_platform.h"
#include "loc_scanner.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>

namespace loc {

namespace {

std::string ToAbsolutePath(const std::string& path) {
  try {
    return std::filesystem::absolute(path).string();
  } catch (...) {
    return path;
  }
}

std::string ToFileUri(const std::string& abs_path) {
  std::string uri = "file:///";
  for (char c : abs_path) {
    if (c == '\\') {
      uri += '/';
    } else {
      uri += c;
    }
  }
  return uri;
}

}  // namespace

IndexBuilder::IndexBuilder(const Options& options) : options_(options) {}

BuildResult IndexBuilder::BuildFull() {
  BuildResult result;

  std::string root_abs = ToAbsolutePath(options_.root_path);
  std::filesystem::path loc_dir =
      std::filesystem::path(root_abs) / options_.loc_dir_name;

  try {
    std::filesystem::create_directories(loc_dir / "service");
    std::filesystem::create_directories(loc_dir / "logs");
  } catch (const std::exception& e) {
    result.error_message =
        std::string("Failed to create .LOC directories: ") + e.what();
    return result;
  }

  Scanner::Options scan_opts;
  scan_opts.root_path = root_abs;
  Scanner scanner(scan_opts);
  std::vector<ScannedFile> files;
  std::vector<std::string> errors;
  if (!scanner.Scan(files, errors)) {
    result.error_message = "Scan failed.";
    return result;
  }

  auto build_start = std::chrono::system_clock::now();
  uint64_t build_time_ns = static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          build_start.time_since_epoch())
          .count());

  // -----------------------------------------------------------------
  // Item 3: Assign file IDs once, before indexing, for ALL files.
  // -----------------------------------------------------------------
  FileId next_file_id = 1;
  for (auto& file : files) {
    file.file_id = next_file_id++;
  }

  ArenaAllocator arena;
  StringPool pool(arena);
  SymbolIndex index(arena);

  // -----------------------------------------------------------------
  // Item 2: Aggregate postings per (symbol, file).
  // -----------------------------------------------------------------
  struct OccurrenceKey {
    std::string symbol_text;
    FileId file_id;
    bool operator<(const OccurrenceKey& other) const {
      if (symbol_text != other.symbol_text) return symbol_text < other.symbol_text;
      return file_id < other.file_id;
    }
  };
  std::map<OccurrenceKey, std::vector<Position>> occurrence_map;
  std::map<std::string, uint32_t> symbol_kind_map;

  for (const auto& file : files) {
    if (file.file_status != FileStatus::kIndexed) {
      continue;
    }
    for (const auto& symbol : file.symbols) {
      OccurrenceKey key{symbol.text, file.file_id};
      Position pos = {};
      pos.line = symbol.line;
      pos.character = symbol.column;
      pos.byte_offset = symbol.byte_offset;
      occurrence_map[key].push_back(pos);
      symbol_kind_map[symbol.text] |= symbol.kind_mask;
    }
  }

  // Add aggregated postings to the index.
  for (auto& entry : occurrence_map) {
    StringId sid = pool.Intern(entry.first.symbol_text);
    SymbolId sym = index.FindSymbol(sid);
    if (sym == 0) {
      uint32_t kind_mask = 0;
      auto it = symbol_kind_map.find(entry.first.symbol_text);
      if (it != symbol_kind_map.end()) kind_mask = it->second;
      sym = index.AddSymbol(sid, kind_mask);
    }
    auto& positions = entry.second;
    std::sort(positions.begin(), positions.end(),
              [](const Position& a, const Position& b) {
                if (a.line != b.line) return a.line < b.line;
                if (a.character != b.character) return a.character < b.character;
                return a.byte_offset < b.byte_offset;
              });
    std::vector<ScopeRef> scope_refs;
    index.AddPosting(sym, entry.first.file_id, positions, scope_refs);
  }

  index.Finalize(pool);

  // -----------------------------------------------------------------
  // Item 4: Crash-safe persistence (temp file + atomic rename).
  // -----------------------------------------------------------------
  std::string index_path = (loc_dir / kIndexFileName).string();
  std::string files_path = (loc_dir / kFilesFileName).string();
  std::string lineidx_path = (loc_dir / kLineIdxFileName).string();
  std::string manifest_path = (loc_dir / kManifestFileName).string();

  std::string index_temp = index_path + ".tmp";
  std::string files_temp = files_path + ".tmp";
  std::string lineidx_temp = lineidx_path + ".tmp";
  std::string manifest_temp = manifest_path + ".tmp";

  if (!IndexSerializer::WriteIndex(index_temp, index, pool)) {
    result.error_message = "Failed to write index-v1.bin.";
    return result;
  }

  if (!WriteFilesTable(files_temp, files)) {
    result.error_message = "Failed to write files-v1.bin.";
    return result;
  }

  if (!WriteLineIndex(lineidx_temp, files)) {
    result.error_message = "Failed to write lineidx-v1.bin.";
    return result;
  }

  // Compute CRC64 checksums for manifest.
  auto ComputeFileCrc64 = [](const std::string& path) -> uint64_t {
    std::ifstream file(path, std::ios::binary);
    if (!file) return 0;
    file.seekg(0, std::ios::end);
    size_t size = static_cast<size_t>(file.tellg());
    file.seekg(0, std::ios::beg);
    if (size == 0) return 0;
    std::vector<char> buffer(size);
    file.read(buffer.data(), static_cast<std::streamsize>(size));
    if (!file) return 0;
    return ComputeCrc64(buffer.data(), size);
  };

  uint64_t index_checksum = ComputeFileCrc64(index_temp);
  uint64_t files_checksum = ComputeFileCrc64(files_temp);
  uint64_t lineidx_checksum = ComputeFileCrc64(lineidx_temp);

  ManifestSummary manifest = BuildManifest(files, errors, build_time_ns,
                                           index_checksum, files_checksum,
                                           lineidx_checksum);

  if (!WriteManifest(manifest_temp, manifest)) {
    result.error_message = "Failed to write manifest.json.";
    return result;
  }

  // Atomically publish all artifacts (manifest LAST).
  if (!AtomicReplaceFile(index_temp, index_path)) {
    result.error_message = "Failed to publish index-v1.bin.";
    return result;
  }
  if (!AtomicReplaceFile(files_temp, files_path)) {
    result.error_message = "Failed to publish files-v1.bin.";
    return result;
  }
  if (!AtomicReplaceFile(lineidx_temp, lineidx_path)) {
    result.error_message = "Failed to publish lineidx-v1.bin.";
    return result;
  }
  if (!AtomicReplaceFile(manifest_temp, manifest_path)) {
    result.error_message = "Failed to publish manifest.json.";
    return result;
  }

  result.success = true;
  result.manifest = std::move(manifest);
  return result;
}

BuildResult IndexBuilder::BuildIncremental() {
  BuildResult result;
  result.error_message = "Incremental build not implemented.";
  return result;
}

bool IndexBuilder::WriteFilesTable(const std::string& path,
                                   const std::vector<ScannedFile>& files) {
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }

  struct Header {
    uint32_t magic;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t reserved;
    uint64_t file_count;
    uint64_t reserved2;
  };
  static_assert(sizeof(Header) == 32, "Header size mismatch");

  Header header = {};
  header.magic = kFilesMagicValue;
  header.version_major = kLocSchemaVersionMajor;
  header.version_minor = kLocSchemaVersionMinor;
  header.file_count = files.size();

  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  if (!file) {
    return false;
  }

  std::string string_blob;
  string_blob.reserve(files.size() * 32);

  std::vector<FileEntry> entries;
  entries.reserve(files.size());
  for (const auto& f : files) {
    FileEntry entry = {};
    entry.file_id = f.file_id;
    entry.uri_offset = static_cast<uint32_t>(string_blob.size());
    entry.uri_length = static_cast<uint32_t>(f.relative_path.size());
    string_blob.append(f.relative_path);
    string_blob.push_back('\0');

    entry.size_bytes = f.size_bytes;
    entry.mtime_ns = f.mtime_ns;
    entry.content_hash64 = f.content_hash64;
    entry.language_id = f.language_id;
    entry.extraction_mode = f.extraction_mode;
    entry.file_status = f.file_status;
    entry.last_index_generation = 1;
    entry.parse_error_count = 0;
    entries.push_back(entry);
  }

  if (!entries.empty()) {
    file.write(reinterpret_cast<const char*>(entries.data()),
               entries.size() * sizeof(FileEntry));
    if (!file) {
      return false;
    }
  }

  if (!string_blob.empty()) {
    file.write(string_blob.data(), string_blob.size());
    if (!file) {
      return false;
    }
  }

  return file.good();
}

bool IndexBuilder::WriteLineIndex(const std::string& path,
                                  const std::vector<ScannedFile>& files) {
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }

  struct Header {
    uint32_t magic;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t reserved;
    uint64_t file_count;
    uint64_t reserved2;
  };
  static_assert(sizeof(Header) == 32, "Header size mismatch");

  Header header = {};
  header.magic = kLineIdxMagicValue;
  header.version_major = kLocSchemaVersionMajor;
  header.version_minor = kLocSchemaVersionMinor;
  header.file_count = files.size();

  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  if (!file) {
    return false;
  }

  uint32_t line_start_idx = 0;
  std::vector<LineIndexEntry> line_entries;
  line_entries.reserve(files.size());
  std::vector<uint64_t> all_line_starts;

  for (const auto& f : files) {
    LineIndexEntry entry = {};
    entry.line_starts_begin = line_start_idx;
    entry.line_count = static_cast<uint32_t>(f.line_starts.size());
    line_entries.push_back(entry);
    line_start_idx += entry.line_count;

    all_line_starts.insert(all_line_starts.end(), f.line_starts.begin(),
                           f.line_starts.end());
  }

  if (!line_entries.empty()) {
    file.write(reinterpret_cast<const char*>(line_entries.data()),
               line_entries.size() * sizeof(LineIndexEntry));
    if (!file) {
      return false;
    }
  }

  if (!all_line_starts.empty()) {
    file.write(reinterpret_cast<const char*>(all_line_starts.data()),
               all_line_starts.size() * sizeof(uint64_t));
    if (!file) {
      return false;
    }
  }

  return file.good();
}

ManifestSummary IndexBuilder::BuildManifest(
    const std::vector<ScannedFile>& files,
    const std::vector<std::string>& errors, uint64_t build_time_ns,
    uint64_t index_checksum, uint64_t files_checksum,
    uint64_t lineidx_checksum) {
  (void)errors;
  ManifestSummary manifest;
  manifest.index_checksum = index_checksum;
  manifest.files_checksum = files_checksum;
  manifest.lineidx_checksum = lineidx_checksum;
  manifest.schema_version_major = kLocSchemaVersionMajor;
  manifest.schema_version_minor = kLocSchemaVersionMinor;
  manifest.index_build_time_ns = build_time_ns;
  manifest.index_generation = build_time_ns;
  manifest.root_uri = ToFileUri(ToAbsolutePath(options_.root_path));
  manifest.extraction_profile = "heuristic-v1";
  manifest.last_full_scan_time_ns = build_time_ns;
  manifest.index_state = IndexState::kReady;
  manifest.watcher_health_state = IndexState::kReady;

  uint32_t skipped_count = 0;

  std::vector<LanguageExtractionSummary> lang_summaries;
  for (const auto& f : files) {
    if (f.file_status != FileStatus::kIndexed) {
      skipped_count++;
      continue;
    }
    bool found = false;
    for (auto& s : lang_summaries) {
      if (s.language_id == f.language_id && s.mode == f.extraction_mode) {
        s.file_count++;
        found = true;
        break;
      }
    }
    if (!found) {
      LanguageExtractionSummary s = {};
      s.language_id = f.language_id;
      s.mode = f.extraction_mode;
      s.file_count = 1;
      lang_summaries.push_back(s);
    }
  }

  std::vector<SkippedReasonCounter> skip_counters;
  for (const auto& f : files) {
    if (f.file_status == FileStatus::kIndexed) {
      continue;
    }
    bool found = false;
    for (auto& s : skip_counters) {
      if (s.reason == f.file_status) {
        s.count++;
        found = true;
        break;
      }
    }
    if (!found) {
      SkippedReasonCounter s = {};
      s.reason = f.file_status;
      s.count = 1;
      skip_counters.push_back(s);
    }
  }

  manifest.source_file_count =
      static_cast<uint32_t>(files.size()) - skipped_count;
  manifest.skipped_file_count = skipped_count;
  manifest.language_summaries = std::move(lang_summaries);
  manifest.skipped_reason_counters = std::move(skip_counters);

  return manifest;
}

}  // namespace loc
