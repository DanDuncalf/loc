#include "loc_manifest.h"

#include <cstdio>
#include <fstream>

namespace loc {

namespace {

const char* IndexStateToString(IndexState state) {
  switch (state) {
    case IndexState::kReady:
      return "ready";
    case IndexState::kBuilding:
      return "building";
    case IndexState::kRepairing:
      return "repairing";
    case IndexState::kPartial:
      return "partial";
    case IndexState::kDegraded:
      return "degraded";
    case IndexState::kCorrupt:
      return "corrupt";
  }
  return "unknown";
}

const char* ExtractionModeToString(ExtractionMode mode) {
  switch (mode) {
    case ExtractionMode::kParser:
      return "parser";
    case ExtractionMode::kHeuristic:
      return "heuristic";
    case ExtractionMode::kNone:
      return "none";
  }
  return "unknown";
}

const char* FileStatusToString(FileStatus status) {
  switch (status) {
    case FileStatus::kIndexed:
      return "indexed";
    case FileStatus::kSkipped:
      return "skipped";
    case FileStatus::kParseFailed:
      return "parse_failed";
    case FileStatus::kBinary:
      return "binary";
    case FileStatus::kOversize:
      return "oversize";
  }
  return "unknown";
}

}  // namespace

JsonWriter::JsonWriter() {}

void JsonWriter::WriteIndent() {
  // Compact JSON: no indentation.
}

void JsonWriter::WriteComma() {
  if (!first_in_container_) {
    oss_ << ',';
  }
  first_in_container_ = false;
}

void JsonWriter::BeginObject() {
  WriteComma();
  oss_ << '{';
  first_in_container_ = true;
  ++indent_;
}

void JsonWriter::BeginObject(const char* key) {
  WriteComma();
  oss_ << '"' << key << "\":{";
  first_in_container_ = true;
  ++indent_;
}

void JsonWriter::EndObject() {
  --indent_;
  oss_ << '}';
  first_in_container_ = false;
}

void JsonWriter::BeginArray(const char* key) {
  WriteComma();
  oss_ << '"' << key << "\":[";
  first_in_container_ = true;
  ++indent_;
}

void JsonWriter::EndArray() {
  --indent_;
  oss_ << ']';
  first_in_container_ = false;
}

namespace {

void AppendJsonEscapedString(std::ostream& os, const char* value) {
  for (const char* p = value; *p; ++p) {
    unsigned char c = static_cast<unsigned char>(*p);
    switch (c) {
      case '"':  os << "\\\""; break;
      case '\\': os << "\\\\"; break;
      case '\b': os << "\\b";  break;
      case '\f': os << "\\f";  break;
      case '\n': os << "\\n";  break;
      case '\r': os << "\\r";  break;
      case '\t': os << "\\t";  break;
      default:
        if (c < 0x20) {
          char buf[7];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          os << buf;
        } else {
          os << static_cast<char>(c);
        }
    }
  }
}

}  // namespace

void JsonWriter::WriteKeyValue(const char* key, const char* value) {
  WriteComma();
  oss_ << '"' << key << "\":\"";
  AppendJsonEscapedString(oss_, value);
  oss_ << '"';
}

void JsonWriter::WriteKeyValue(const char* key, uint64_t value) {
  WriteComma();
  oss_ << '"' << key << "\":" << value;
}

void JsonWriter::WriteKeyValue(const char* key, int64_t value) {
  WriteComma();
  oss_ << '"' << key << "\":" << value;
}

void JsonWriter::WriteKeyValue(const char* key, uint32_t value) {
  WriteComma();
  oss_ << '"' << key << "\":" << value;
}

void JsonWriter::WriteKeyValue(const char* key, int32_t value) {
  WriteComma();
  oss_ << '"' << key << "\":" << value;
}

void JsonWriter::WriteKeyValue(const char* key, bool value) {
  WriteComma();
  oss_ << '"' << key << "\":" << (value ? "true" : "false");
}

void JsonWriter::WriteRaw(const char* raw) {
  WriteComma();
  oss_ << raw;
}

std::string JsonWriter::Str() const {
  return oss_.str();
}

bool WriteManifest(const std::string& path,
                   const ManifestSummary& manifest) {
  JsonWriter w;
  w.BeginObject();
  w.WriteKeyValue("schema_version_major", manifest.schema_version_major);
  w.WriteKeyValue("schema_version_minor", manifest.schema_version_minor);
  w.WriteKeyValue("index_build_time_ns", manifest.index_build_time_ns);
  w.WriteKeyValue("index_generation", manifest.index_generation);
  w.WriteKeyValue("root_fingerprint", manifest.root_fingerprint);
  w.WriteKeyValue("root_uri", manifest.root_uri.c_str());
  w.WriteKeyValue("extraction_profile", manifest.extraction_profile.c_str());
  w.WriteKeyValue("generator_version", manifest.generator_version.c_str());
  w.WriteKeyValue("index_checksum", manifest.index_checksum);
  w.WriteKeyValue("files_checksum", manifest.files_checksum);
  w.WriteKeyValue("lineidx_checksum", manifest.lineidx_checksum);
  w.WriteKeyValue("last_full_scan_time_ns", manifest.last_full_scan_time_ns);
  w.WriteKeyValue("last_incremental_scan_time_ns",
                  manifest.last_incremental_scan_time_ns);
  w.WriteKeyValue("index_state", IndexStateToString(manifest.index_state));
  w.WriteKeyValue("watcher_health_state",
                  IndexStateToString(manifest.watcher_health_state));
  w.WriteKeyValue("dirty_path_count_estimate",
                  manifest.dirty_path_count_estimate);
  w.WriteKeyValue("source_file_count", manifest.source_file_count);
  w.WriteKeyValue("skipped_file_count", manifest.skipped_file_count);

  w.BeginArray("language_summaries");
  for (const auto& lang : manifest.language_summaries) {
    w.BeginObject();
    w.WriteKeyValue("language_id", lang.language_id);
    w.WriteKeyValue("mode", ExtractionModeToString(lang.mode));
    w.WriteKeyValue("file_count", lang.file_count);
    w.EndObject();
  }
  w.EndArray();

  w.BeginArray("skipped_reason_counters");
  for (const auto& reason : manifest.skipped_reason_counters) {
    w.BeginObject();
    w.WriteKeyValue("reason", FileStatusToString(reason.reason));
    w.WriteKeyValue("count", reason.count);
    w.EndObject();
  }
  w.EndArray();

  w.EndObject();

  std::ofstream file(path);
  if (!file) {
    return false;
  }
  file << w.Str();
  return file.good();
}

}  // namespace loc
