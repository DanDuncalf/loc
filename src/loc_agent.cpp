#include "loc_agent.h"

#include "loc_arena.h"
#include "loc_builder.h"
#include "loc_index.h"
#include "loc_manifest.h"
#include "loc_persist.h"
#include "loc_scanner.h"
#include "loc_schema.h"
#include "loc_ipc.h"
#include "loc_service.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace loc {

namespace {

// -------------------------------------------------------------------
// Basic helpers
// -------------------------------------------------------------------

bool StartsWith(const std::string& s, const std::string& prefix) {
  return s.size() >= prefix.size() &&
         std::equal(prefix.begin(), prefix.end(), s.begin());
}

std::string ToLowerAscii(const std::string& s) {
  std::string out = s;
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

bool IsValidAgentQueryKind(const std::string& s) {
  return s == "auto" || s == "symbol" || s == "text" || s == "file" ||
         s == "function" || s == "variable" || s == "class";
}

bool IsValidAgentRole(const std::string& s) {
  return s == "all" || s == "definition" || s == "assignment" ||
         s == "read";
}

bool IsValidSurroundingCodeMode(const std::string& s) {
  return s == "none" || s == "function" || s == "class" ||
         s == "block" || s == "auto";
}

bool IsValidReadinessPolicy(const std::string& s) {
  return s == "build_if_missing" || s == "wait_for_ready" ||
         s == "repair_if_needed" || s == "require_ready";
}

bool IsValidVerificationPolicy(const std::string& s) {
  return s == "none" || s == "stat" || s == "file";
}

bool TryParseUint32(const char* str, uint32_t& out) {
  char* end = nullptr;
  unsigned long val = std::strtoul(str, &end, 10);
  if (end == str || *end != '\0') return false;
  out = static_cast<uint32_t>(val);
  return true;
}

bool TryParseUint64(const char* str, uint64_t& out) {
  char* end = nullptr;
  unsigned long long val = std::strtoull(str, &end, 10);
  if (end == str || *end != '\0') return false;
  out = static_cast<uint64_t>(val);
  return true;
}

ReadinessPolicy ParseReadinessPolicy(const std::string& s) {
  if (s == "build_if_missing") return ReadinessPolicy::build_if_missing;
  if (s == "wait_for_ready") return ReadinessPolicy::wait_for_ready;
  if (s == "repair_if_needed") return ReadinessPolicy::repair_if_needed;
  if (s == "require_ready") return ReadinessPolicy::require_ready;
  return ReadinessPolicy::wait_for_ready;
}

VerificationPolicy ParseVerificationPolicy(const std::string& s) {
  if (s == "none") return VerificationPolicy::none;
  if (s == "stat") return VerificationPolicy::stat;
  if (s == "file") return VerificationPolicy::file;
  return VerificationPolicy::none;
}

const char* ReadinessPolicyName(ReadinessPolicy policy) {
  switch (policy) {
    case ReadinessPolicy::build_if_missing:
      return "build_if_missing";
    case ReadinessPolicy::wait_for_ready:
      return "wait_for_ready";
    case ReadinessPolicy::repair_if_needed:
      return "repair_if_needed";
    case ReadinessPolicy::require_ready:
      return "require_ready";
  }
  return "wait_for_ready";
}

const char* VerificationPolicyName(VerificationPolicy policy) {
  switch (policy) {
    case VerificationPolicy::none:
      return "none";
    case VerificationPolicy::stat:
      return "stat";
    case VerificationPolicy::file:
      return "file";
  }
  return "none";
}

bool SymbolKindMatches(uint32_t kind_mask, const std::string& kind) {
  if (kind == "auto" || kind == "symbol" || kind == "file" ||
      kind.empty()) {
    return true;
  }
  if (kind == "function") return (kind_mask & kKindFunction) != 0;
  if (kind == "variable") return (kind_mask & kKindVariable) != 0;
  if (kind == "class")    return (kind_mask & kKindClass) != 0;
  if (kind == "text")     return true; // text is handled separately
  return false;
}

std::string SymbolKindMaskToJsonArray(uint32_t kind_mask) {
  std::string arr = "[";
  bool first = true;
  auto add = [&arr, &first](const char* name) {
    if (!first) arr += ",";
    first = false;
    arr += "\"";
    arr += name;
    arr += "\"";
  };
  if (kind_mask & kKindFunction) add("function");
  if (kind_mask & kKindVariable) add("variable");
  if (kind_mask & kKindClass)    add("class");
  if (kind_mask & kKindOther)    add("other");
  arr += "]";
  return arr;
}

// Get file extension from a path string
std::string GetExtension(const std::string& path) {
  auto pos = path.rfind('.');
  if (pos == std::string::npos) return "";
  std::string ext = path.substr(pos);
  // Lowercase the extension for matching
  for (auto& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return ext;
}

// Heuristic role classification for a line of code
// Returns: "definition", "assignment", or "read"
std::string ClassifyLineRole(const std::string& line, const std::string& ext) {
  // Definition patterns
  // C-like: function defs, class/struct/enum declarations
  static std::regex cDefPattern(R"re(^\s*(?:static\s+|virtual\s+|inline\s+|explicit\s+|friend\s+)*(?:\w+[\s*&:<>~]+)+\w+\s*\([^)]*\)\s*(?:const\s*|override\s*|final\s*|noexcept\s*)*\s*(?:\{|;))re", std::regex::ECMAScript);
  static std::regex typeDefPattern(R"re(^\s*(?:template\s*<[^>]*>\s*)?(?:class|struct|enum|interface|namespace)\s+\w+)re", std::regex::ECMAScript);
  static std::regex usingPattern(R"(^\s*(?:using|typedef)\s+)", std::regex::ECMAScript);
  
  if (std::regex_search(line, cDefPattern) ||
      std::regex_search(line, typeDefPattern) ||
      std::regex_search(line, usingPattern)) {
    return "definition";
  }
  
  // Language-specific definitions
  if (ext == ".py" || ext == ".pyw") {
    static std::regex pyDef(R"(^\s*def\s+\w+|^\s*class\s+\w+|^\s*@\w+)", std::regex::ECMAScript);
    if (std::regex_search(line, pyDef)) return "definition";
  }
  if (ext == ".js" || ext == ".jsx" || ext == ".ts" || ext == ".tsx") {
    static std::regex jsDef(R"re(^\s*(?:function\s+\w+|class\s+\w+|const\s+\w+\s*=|let\s+\w+\s*=|var\s+\w+\s*=))re", std::regex::ECMAScript);
    if (std::regex_search(line, jsDef)) return "definition";
  }
  if (ext == ".go") {
    static std::regex goDef(R"re(^\s*func\s+\w+|^\s*type\s+\w+\s+(?:struct|interface)|^\s*var\s+\w+\s*=|^\s*const\s+\w+\s*=)re", std::regex::ECMAScript);
    if (std::regex_search(line, goDef)) return "definition";
  }
  if (ext == ".rs") {
    static std::regex rsDef(R"re(^\s*(?:pub\s+)?(?:fn\s+\w+|struct\s+\w+|enum\s+\w+|trait\s+\w+|type\s+\w+|let\s+(?:mut\s+)?\w+\s*=))re", std::regex::ECMAScript);
    if (std::regex_search(line, rsDef)) return "definition";
  }
  if (ext == ".rb") {
    static std::regex rbDef(R"(^\s*def\s+\w+|^\s*class\s+\w+|^\s*module\s+\w+)", std::regex::ECMAScript);
    if (std::regex_search(line, rbDef)) return "definition";
  }
  if (ext == ".php") {
    static std::regex phpDef(R"(\bfunction\s+\w+|\bclass\s+\w+|\$\w+\s*=)", std::regex::ECMAScript);
    if (std::regex_search(line, phpDef)) return "definition";
  }
  if (ext == ".swift") {
    static std::regex swiftDef(R"re(^\s*(?:func\s+\w+|class\s+\w+|struct\s+\w+|enum\s+\w+|let\s+\w+\s*=|var\s+\w+\s*=))re", std::regex::ECMAScript);
    if (std::regex_search(line, swiftDef)) return "definition";
  }
  
  // Assignment patterns: line has assignment operators but not ==
  if (line.find('=') != std::string::npos && line.find("==") == std::string::npos) {
    static std::regex assignOp(R"re([^=!<>]=[^=]|[\+\-*/%&|^]=|<<=|>>=|:=)re", std::regex::ECMAScript);
    if (std::regex_search(line, assignOp)) return "assignment";
  }
  
  return "read";
}

uint64_t ComputeFnv1aHash(const std::string& content) {
  constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
  constexpr uint64_t kPrime = 1099511628211ULL;
  uint64_t hash = kOffsetBasis;
  for (unsigned char byte : content) {
    hash ^= static_cast<uint64_t>(byte);
    hash *= kPrime;
  }
  return hash;
}

bool ReadFileToString(const std::string& path, std::string& out) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  file.seekg(0, std::ios::end);
  size_t size = static_cast<size_t>(file.tellg());
  file.seekg(0, std::ios::beg);
  out.resize(size);
  if (size > 0) {
    file.read(out.data(), static_cast<std::streamsize>(size));
    if (!file && !file.eof()) return false;
    out.resize(static_cast<size_t>(file.gcount()));
  }
  return true;
}

// -------------------------------------------------------------------
// JSON string escaping (for raw content)
// -------------------------------------------------------------------

void WriteEscapedKeyValue(JsonWriter& w, const char* key,
                          const std::string& value) {
  std::string raw;
  raw.reserve(value.size() + std::strlen(key) + 5);
  raw.push_back('"');
  raw.append(key);
  raw.append("\":\"");
  for (unsigned char c : value) {
    switch (c) {
      case '"': raw.append("\\\""); break;
      case '\\': raw.append("\\\\"); break;
      case '\b': raw.append("\\b"); break;
      case '\f': raw.append("\\f"); break;
      case '\n': raw.append("\\n"); break;
      case '\r': raw.append("\\r"); break;
      case '\t': raw.append("\\t"); break;
      default:
        if (c < 0x20) {
          char buf[7];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          raw.append(buf);
        } else {
          raw.push_back(static_cast<char>(c));
        }
    }
  }
  raw.push_back('"');
  w.WriteRaw(raw.c_str());
}

// -------------------------------------------------------------------
// NDJSON helpers
// -------------------------------------------------------------------

void WriteErrorJson(std::ostream& os, const char* code, const char* message) {
  JsonWriter w;
  w.BeginObject();
  w.WriteKeyValue("type", "error");
  w.WriteKeyValue("code", code);
  w.WriteKeyValue("message", message);
  w.EndObject();
  os << w.Str() << "\n";
}

void WriteBeginJson(std::ostream& os, const char* index_state,
                    const std::string& root) {
  JsonWriter w;
  w.BeginObject();
  w.WriteKeyValue("type", "begin");
  w.WriteKeyValue("index_state", index_state);
  w.WriteKeyValue("root", root.c_str());
  w.EndObject();
  os << w.Str() << "\n";
}

void WriteEndJson(std::ostream& os, uint32_t symbol_count, uint32_t file_count,
                  uint32_t position_count, const char* request_id = nullptr) {
  JsonWriter w;
  w.BeginObject();
  w.WriteKeyValue("type", "end");
  if (request_id != nullptr && request_id[0] != '\0') {
    w.WriteKeyValue("request_id", request_id);
  }
  w.WriteKeyValue("symbol_count", symbol_count);
  w.WriteKeyValue("file_count", file_count);
  w.WriteKeyValue("position_count", position_count);
  w.EndObject();
  os << w.Str() << "\n";
}

// -------------------------------------------------------------------
// Files table reader
// -------------------------------------------------------------------

bool LoadFilesTable(const std::string& path,
                    std::vector<FileEntry>& out_entries,
                    std::string& out_strings) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;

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
  file.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!file || header.magic != 0x46494C45) return false;

  out_entries.resize(header.file_count);
  if (header.file_count > 0) {
    file.read(reinterpret_cast<char*>(out_entries.data()),
              header.file_count * sizeof(FileEntry));
    if (!file) return false;
  }

  file.seekg(0, std::ios::end);
  size_t total = static_cast<size_t>(file.tellg());
  size_t strings_offset =
      sizeof(header) + static_cast<size_t>(header.file_count) * sizeof(FileEntry);
  if (total > strings_offset) {
    size_t strings_size = total - strings_offset;
    out_strings.resize(strings_size);
    file.seekg(static_cast<std::streamoff>(strings_offset), std::ios::beg);
    file.read(out_strings.data(), static_cast<std::streamsize>(strings_size));
    if (!file) return false;
  } else {
    out_strings.clear();
  }
  return true;
}

std::string GetRelativePath(FileId file_id,
                            const std::vector<FileEntry>& entries,
                            const std::string& strings) {
  if (file_id == 0 || static_cast<size_t>(file_id) > entries.size()) {
    return {};
  }
  const FileEntry& e = entries[file_id - 1];
  if (static_cast<size_t>(e.uri_offset) + e.uri_length > strings.size()) {
    return {};
  }
  return strings.substr(e.uri_offset, e.uri_length);
}

// -------------------------------------------------------------------
// Minimal manifest parser
// -------------------------------------------------------------------

struct ParsedManifest {
  std::string index_state;
  std::string watcher_health_state;
  uint32_t source_file_count = 0;
  uint32_t skipped_file_count = 0;
  uint32_t dirty_path_count_estimate = 0;
  uint64_t index_generation = 0;
  uint64_t index_build_time_ns = 0;
  uint32_t schema_version_major = 0;
  uint32_t schema_version_minor = 0;
};

bool ParseManifestJson(const std::string& text, ParsedManifest& out) {
  std::regex str_re(
      "\"(index_state|watcher_health_state|root_uri|extraction_profile|"
      "generator_version)\"\\s*:\\s*\"([^\"]*)\"");
  std::smatch m;
  std::string::const_iterator search_start(text.cbegin());
  while (std::regex_search(search_start, text.cend(), m, str_re)) {
    std::string key = m[1].str();
    std::string val = m[2].str();
    if (key == "index_state") out.index_state = val;
    else if (key == "watcher_health_state") out.watcher_health_state = val;
    search_start = m.suffix().first;
  }

  std::regex int_re(
      "\"(source_file_count|skipped_file_count|dirty_path_count_estimate|"
      "index_generation|schema_version_major|schema_version_minor|"
      "index_build_time_ns)\"\\s*:\\s*(\\d+)");
  search_start = text.cbegin();
  while (std::regex_search(search_start, text.cend(), m, int_re)) {
    std::string key = m[1].str();
    unsigned long long val = std::strtoull(m[2].str().c_str(), nullptr, 10);
    if (key == "source_file_count")
      out.source_file_count = static_cast<uint32_t>(val);
    else if (key == "skipped_file_count")
      out.skipped_file_count = static_cast<uint32_t>(val);
    else if (key == "dirty_path_count_estimate")
      out.dirty_path_count_estimate = static_cast<uint32_t>(val);
    else if (key == "index_generation")
      out.index_generation = val;
    else if (key == "index_build_time_ns")
      out.index_build_time_ns = val;
    else if (key == "schema_version_major")
      out.schema_version_major = static_cast<uint32_t>(val);
    else if (key == "schema_version_minor")
      out.schema_version_minor = static_cast<uint32_t>(val);
    search_start = m.suffix().first;
  }
  return true;
}

// -------------------------------------------------------------------
// Outline extraction (replicated from scanner logic)
// -------------------------------------------------------------------

enum OutlineKind {
  kOutlineFunction = 1,
  kOutlineClass = 2,
  kOutlineVariable = 4,
  kOutlineOther = 8
};

struct OutlineEntry {
  std::string text;
  uint32_t kind_mask = 0;
  uint32_t line = 0;
};

void ExtractOutlineFromContent(const std::string& content,
                               uint32_t language_id,
                               std::vector<OutlineEntry>& out) {
  std::smatch match;
  size_t pos = 0;
  uint32_t line_number = 1;

  while (pos <= content.size()) {
    size_t line_end = pos;
    while (line_end < content.size() && content[line_end] != '\n' &&
           content[line_end] != '\r') {
      ++line_end;
    }
    if (line_end > pos) {
      std::string line(content.data() + pos, line_end - pos);
      try {
        switch (language_id) {
          case 1:  // C/C++
          case 6:  // Java
          case 7:  // C#
          {
            static const std::regex kFunc(
                R"(^(?:[\t ]*(?:[\w:]+[\t ]+)*)(\w+)[\t ]*\()");
            static const std::regex kClass(
                R"(^[\t ]*(?:class|struct|enum|union|namespace|interface)[\t ]+(\w+))");
            if (std::regex_search(line, match, kClass)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              out.push_back({match[1].str(), kOutlineFunction, line_number});
            }
            break;
          }
          case 2:  // Python
          {
            static const std::regex kFunc(R"(^[\t ]*def[\t ]+(\w+)[\t ]*\()");
            static const std::regex kClass(R"(^[\t ]*class[\t ]+(\w+))");
            if (std::regex_search(line, match, kClass)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              out.push_back({match[1].str(), kOutlineFunction, line_number});
            }
            break;
          }
          case 3:  // JS/TS
          {
            static const std::regex kFunc(
                R"(^[\t ]*(?:function[\t ]+(\w+)|(?:const|let|var)[\t ]+(\w+)[\t ]*=[\t ]*(?:function|\(|\w+[\t ]*=>)|(\w+)[\t ]*\([^)]*\)[\t ]*\{))");
            static const std::regex kClass(R"(^[\t ]*class[\t ]+(\w+))");
            if (std::regex_search(line, match, kClass)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              std::string name;
              if (match[1].matched) name = match[1].str();
              else if (match[2].matched) name = match[2].str();
              else if (match[3].matched) name = match[3].str();
              if (!name.empty()) {
                out.push_back({name, kOutlineFunction, line_number});
              }
            }
            break;
          }
          case 4:  // Go
          {
            static const std::regex kFunc(
                R"(^[\t ]*func[\t ]+(?:\([^)]+\)[\t ]+)?(\w+)[\t ]*\()");
            static const std::regex kType(R"(^[\t ]*type[\t ]+(\w+))");
            if (std::regex_search(line, match, kType)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              out.push_back({match[1].str(), kOutlineFunction, line_number});
            }
            break;
          }
          case 5:  // Rust
          {
            static const std::regex kFunc(R"(^[\t ]*fn[\t ]+(\w+)[\t ]*\()");
            static const std::regex kType(
                R"(^[\t ]*(?:struct|enum|trait|impl)[\t ]+(?:<[^>]+>[\t ]+)?(\w+))");
            if (std::regex_search(line, match, kType)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              out.push_back({match[1].str(), kOutlineFunction, line_number});
            }
            break;
          }
          default:
          {
            static const std::regex kDef(
                R"(^[\t ]*(?:class|struct|enum|interface|trait|type|namespace|module)[\t ]+(\w+))");
            static const std::regex kFunc(
                R"(^[\t ]*(?:def|fn|func|function)[\t ]+(\w+))");
            if (std::regex_search(line, match, kDef)) {
              out.push_back({match[1].str(), kOutlineClass, line_number});
            } else if (std::regex_search(line, match, kFunc)) {
              out.push_back({match[1].str(), kOutlineFunction, line_number});
            }
            break;
          }
        }
      } catch (const std::regex_error&) {
        // skip line
      }
    }
    if (line_end >= content.size()) break;
    if (content[line_end] == '\r') {
      ++line_end;
      if (line_end < content.size() && content[line_end] == '\n') ++line_end;
    } else if (content[line_end] == '\n') {
      ++line_end;
    }
    pos = line_end;
    ++line_number;
  }
}

uint32_t DetectLanguageIdByExt(const std::string& ext) {
  std::string e = ext;
  std::transform(e.begin(), e.end(), e.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (e == ".cpp" || e == ".cc" || e == ".cxx" || e == ".c" ||
      e == ".h" || e == ".hpp" || e == ".hh" || e == ".hxx") {
    return 1;
  }
  if (e == ".py" || e == ".pyw") return 2;
  if (e == ".js" || e == ".jsx" || e == ".ts" || e == ".tsx" || e == ".mjs") return 3;
  if (e == ".go") return 4;
  if (e == ".rs") return 5;
  if (e == ".java" || e == ".kt") return 6;
  if (e == ".cs") return 7;
  if (e == ".rb") return 8;
  if (e == ".sh" || e == ".bash" || e == ".zsh" || e == ".ps1") return 9;
  return 10;  // generic / other
}

// -------------------------------------------------------------------
// Simple glob matcher
// -------------------------------------------------------------------

bool GlobMatch(const std::string& pattern, const std::string& text) {
  size_t p = 0, t = 0;
  size_t star = std::string::npos, star_t = std::string::npos;
  while (t < text.size()) {
    if (p < pattern.size() &&
        (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star = p++;
      star_t = t;
    } else if (star != std::string::npos) {
      p = star + 1;
      t = ++star_t;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

// -------------------------------------------------------------------
// Path and security helpers
// -------------------------------------------------------------------

std::string NormalizePathForComparison(const std::string& path) {
  try {
    return fs::path(path).lexically_normal().generic_string();
  } catch (...) {
    return path;
  }
}

bool ValidatePathContained(const std::string& root, const std::string& user_path) {
  try {
    fs::path root_abs = fs::absolute(root);
    fs::path target_abs = fs::absolute(user_path);
    fs::path rel = fs::relative(target_abs, root_abs);
    std::string rel_str = rel.generic_string();
    if (!rel_str.empty() && rel_str[0] == '.') {
      return false;
    }
    return true;
  } catch (...) {
    return false;
  }
}

bool ReadFileToStringWithCap(const std::string& path, std::string& out,
                             size_t max_bytes) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  file.seekg(0, std::ios::end);
  auto size_raw = file.tellg();
  if (size_raw < 0) return false;
  size_t size = static_cast<size_t>(size_raw);
  if (size > max_bytes) return false;
  file.seekg(0, std::ios::beg);
  out.resize(size);
  if (size > 0) {
    file.read(out.data(), static_cast<std::streamsize>(size));
    if (!file && !file.eof()) return false;
    out.resize(static_cast<size_t>(file.gcount()));
  }
  return true;
}

std::string GenerateRequestId() {
  static std::mt19937 rng(static_cast<uint32_t>(
      std::chrono::steady_clock::now().time_since_epoch().count()));
  std::uniform_int_distribution<int> dist(0, 15);
  std::string id;
  id.reserve(16);
  for (int i = 0; i < 16; ++i) {
    id.push_back("0123456789abcdef"[dist(rng)]);
  }
  return id;
}

bool ShouldSkipDirectoryName(const std::string& name) {
  if (name.empty()) return false;
  if (name[0] == '.') return true;
  if (name == "node_modules" || name == "build" || name == "__pycache__" ||
      name == ".vs" || name == "out" || name == "dist" || name == "vendor") {
    return true;
  }
  return false;
}

bool ShouldSkipFileName(const std::string& name) {
  if (name.empty()) return true;
  if (name[0] == '.') return true;
  size_t dot = name.rfind('.');
  if (dot == std::string::npos) return true;
  std::string ext = name.substr(dot);
  std::transform(ext.begin(), ext.end(), ext.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  static const std::vector<std::string> kKnownExts = {
      ".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh", ".hxx",
      ".py", ".pyw", ".js", ".jsx", ".ts", ".tsx", ".mjs",
      ".go", ".rs", ".java", ".kt", ".cs", ".rb",
      ".sh", ".bash", ".zsh", ".ps1",
      ".md", ".txt", ".json", ".xml", ".yaml", ".yml", ".toml",
      ".html", ".htm", ".css", ".scss", ".less",
      ".sql", ".proto", ".pb", ".lua", ".php",
      ".swift", ".m", ".mm", ".r", ".gradle", ".groovy",
      ".ini", ".cfg", ".conf", ".properties", ".cmake", ".bat",
  };
  for (const auto& known : kKnownExts) {
    if (ext == known) return false;
  }
  return true;
}

// -------------------------------------------------------------------
// Command implementations
// -------------------------------------------------------------------

int RunQuery(const AgentRequest& request) {
  std::string term;
  if (!request.terms.empty()) {
    term = request.terms[0];
  } else {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_symbol_request",
                     "No symbol provided.");
    } else {
      std::cout << "error: invalid_symbol_request - No symbol provided.\n";
    }
    return 1;
  }

  std::string root = request.root.value_or(".");
  try {
    root = fs::absolute(root).string();
  } catch (...) {
    // keep as-is
  }

  std::string loc_dir = (fs::path(root) / ".LOC").string();
  std::string index_path = (fs::path(loc_dir) / kIndexFileName).string();

  if (!fs::exists(index_path)) {
    if (request.readiness_policy == ReadinessPolicy::build_if_missing) {
      IndexBuilder::Options opts;
      opts.root_path = root;
      IndexBuilder builder(opts);
      auto result = builder.BuildFull();
      if (!result.success) {
        if (request.json) {
          WriteErrorJson(std::cout, "index_missing",
                         result.error_message.c_str());
        } else {
          std::cout << "error: index_missing - " << result.error_message
                    << "\n";
        }
        return 1;
      }
    } else {
      if (request.json) {
        WriteErrorJson(std::cout, "index_missing",
                       "No .LOC index found. Run 'loc --agent:index <root>' "
                       "to build.");
      } else {
        std::cout << "error: index_missing - No .LOC index found. Run "
                     "'loc --agent:index <root>' to build.\n";
      }
      return 1;
    }
  }

  ArenaAllocator arena;
  StringPool pool(arena);
  SymbolIndex index(arena);
  if (IndexSerializer::ReadIndex(index_path, arena, index, pool) !=
      LoadStatus::kOk) {
    if (request.json) {
      WriteErrorJson(std::cout, "index_not_ready", "Index is not ready.");
    } else {
      std::cout << "error: index_not_ready - Index is not ready.\n";
    }
    return 1;
  }

  std::vector<FileEntry> file_entries;
  std::string file_strings;
  std::string files_path = (fs::path(loc_dir) / kFilesFileName).string();
  bool have_files_table = LoadFilesTable(files_path, file_entries, file_strings);

  // Load and validate manifest
  std::string manifest_path = (fs::path(loc_dir) / kManifestFileName).string();
  ParsedManifest pm;
  bool have_manifest = false;
  if (fs::exists(manifest_path)) {
    std::string manifest_text;
    if (ReadFileToString(manifest_path, manifest_text)) {
      have_manifest = ParseManifestJson(manifest_text, pm);
    }
  }

  bool index_ready = have_manifest && pm.index_state == "ready";
  if (!index_ready) {
    if (request.readiness_policy == ReadinessPolicy::require_ready) {
      if (request.json) {
        WriteErrorJson(std::cout, "index_not_ready",
                       "Index is not in ready state.");
      } else {
        std::cout << "error: index_not_ready - Index is not in ready state.\n";
      }
      return 1;
    }
    if (request.readiness_policy == ReadinessPolicy::repair_if_needed) {
      IndexBuilder::Options opts;
      opts.root_path = root;
      IndexBuilder builder(opts);
      auto result = builder.BuildFull();
      if (!result.success) {
        if (request.json) {
          WriteErrorJson(std::cout, "index_repair_failed",
                         result.error_message.c_str());
        } else {
          std::cout << "error: index_repair_failed - " << result.error_message
                    << "\n";
        }
        return 1;
      }
      if (fs::exists(manifest_path)) {
        std::string manifest_text;
        if (ReadFileToString(manifest_path, manifest_text)) {
          have_manifest = ParseManifestJson(manifest_text, pm);
        }
      }
      index_ready = have_manifest && pm.index_state == "ready";
      if (!index_ready) {
        if (request.json) {
          WriteErrorJson(std::cout, "index_not_ready",
                         "Index repair did not reach ready state.");
        } else {
          std::cout << "error: index_not_ready - Index repair did not reach "
                       "ready state.\n";
        }
        return 1;
      }
    }
  }

  // term already resolved above
  bool case_sensitive =
      request.query_options.has_value() ? request.query_options->case_sensitive
                                        : false;
  std::string kind =
      request.query_options.has_value() && request.query_options->kind.has_value()
          ? request.query_options->kind.value()
          : "auto";

  std::string request_id = GenerateRequestId();
  std::string content_source = (kind == "text") ? "live_scan" : "indexed";
  std::string effective_index_state = index_ready ? "ready" : "partial";
  if (kind == "text") effective_index_state = "live_scan";

  bool files_only = request.files_only;

  uint32_t cap_limit = request.limit.value_or(std::numeric_limits<uint32_t>::max());
  uint32_t cap_max_files = cap_limit;
  uint32_t cap_max_positions = std::numeric_limits<uint32_t>::max();
  uint32_t cap_max_tokens = std::numeric_limits<uint32_t>::max();
  uint32_t cap_max_bytes = std::numeric_limits<uint32_t>::max();
  if (request.query_options.has_value()) {
    const auto& qo = request.query_options.value();
    if (qo.max_files_per_symbol.has_value()) cap_max_files = qo.max_files_per_symbol.value();
    if (qo.max_positions_per_file.has_value()) cap_max_positions = qo.max_positions_per_file.value();
    if (qo.max_tokens.has_value()) cap_max_tokens = qo.max_tokens.value();
    if (qo.max_bytes.has_value()) cap_max_bytes = qo.max_bytes.value();
  }

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "begin");
    w.WriteKeyValue("request_id", request_id.c_str());
    w.WriteKeyValue("index_state", effective_index_state.c_str());
    w.WriteKeyValue("readiness_policy",
                    ReadinessPolicyName(request.readiness_policy));
    w.WriteKeyValue("verification_policy",
                    VerificationPolicyName(request.verification_policy));
    w.WriteKeyValue("service_mode", "direct");
    w.WriteKeyValue("kind", kind.c_str());
    w.WriteKeyValue("content_source", content_source.c_str());
    w.WriteKeyValue("root", root.c_str());
    w.EndObject();
    std::cout << w.Str() << "\n";
  }

  uint32_t total_symbols = 0;
  uint32_t total_files = 0;
  uint32_t total_positions = 0;
  bool truncated = false;

  if (kind == "text") {
    std::regex::flag_type flags = std::regex::ECMAScript;
    if (!case_sensitive) flags |= std::regex::icase;
    std::regex re;
    try {
      re.assign(term, flags);
    } catch (const std::regex_error&) {
      if (request.json) {
        WriteErrorJson(std::cout, "invalid_symbol_request",
                       "Invalid regex pattern.");
      } else {
        std::cout << "error: invalid regex pattern.\n";
      }
      return 1;
    }

    struct TextMatch {
      std::string uri;
      std::vector<Position> positions;
      std::vector<std::string> position_roles;  // role per position, role-filtered
    };
    std::vector<TextMatch> matches;

    // Resolve role filter
    std::string role_filter = "all";
    if (request.query_options.has_value() &&
        request.query_options->role.has_value()) {
      role_filter = request.query_options->role.value();
    }

    try {
      for (auto it = fs::recursive_directory_iterator(
               root, fs::directory_options::skip_permission_denied);
           it != fs::recursive_directory_iterator(); ++it) {
        if (it.depth() > 0) {
          std::string dir_name = it->path().filename().string();
          if (!dir_name.empty() && dir_name[0] == '.') {
            it.disable_recursion_pending();
            continue;
          }
        }
        if (!it->is_regular_file()) continue;
        std::string p = it->path().string();
        if (p.find(loc_dir) != std::string::npos) continue;

        std::string content;
        if (!ReadFileToString(p, content)) continue;

        size_t check = std::min(content.size(), static_cast<size_t>(8192));
        bool binary = false;
        for (size_t i = 0; i < check; ++i) {
          if (static_cast<unsigned char>(content[i]) == '\0') {
            binary = true;
            break;
          }
        }
        if (binary) continue;

        size_t offset = 0;
        uint32_t line_num = 1;
        bool any = false;
        std::vector<Position> positions;
        std::vector<std::string> position_roles;
        while (offset <= content.size()) {
          size_t line_end = offset;
          while (line_end < content.size() && content[line_end] != '\n' &&
                 content[line_end] != '\r') {
            ++line_end;
          }
          std::string line(content.data() + offset, line_end - offset);
          std::smatch m;
          if (std::regex_search(line, m, re)) {
            // Apply role filter if active
            if (role_filter != "all") {
              std::string ext = GetExtension(p);
              std::string line_role = ClassifyLineRole(line, ext);
              if ((role_filter == "definition" && line_role != "definition") ||
                  (role_filter == "assignment" && line_role != "assignment") ||
                  (role_filter == "read" && line_role != "read")) {
                goto skip_line;
              }
              position_roles.push_back(line_role);
            }
            Position pos;
            pos.line = line_num;
            pos.character = static_cast<uint32_t>(m.position() + 1);
            pos.byte_offset = static_cast<uint64_t>(offset + m.position());
            positions.push_back(pos);
            any = true;
          }
        skip_line:
          if (line_end >= content.size()) break;
          if (content[line_end] == '\r') {
            ++line_end;
            if (line_end < content.size() && content[line_end] == '\n')
              ++line_end;
          } else if (content[line_end] == '\n') {
            ++line_end;
          }
          offset = line_end;
          ++line_num;
        }
        if (any) {
          fs::path rel;
          try {
            rel = fs::relative(it->path(), fs::path(root));
          } catch (...) {
            rel = it->path();
          }
          TextMatch tm;
          tm.uri = rel.generic_string();
          tm.positions = std::move(positions);
          tm.position_roles = std::move(position_roles);
          matches.push_back(std::move(tm));
        }
      }
    } catch (const std::exception&) {
      // ignore traversal errors
    }

    total_symbols = 1;
    if (request.json) {
      JsonWriter w;
      w.BeginObject();
      w.WriteKeyValue("type", "result");
      w.WriteKeyValue("request_id", request_id.c_str());
      w.WriteKeyValue("symbol", term.c_str());
      w.WriteKeyValue("kind", kind.c_str());
      w.WriteKeyValue("content_source", content_source.c_str());
      w.WriteKeyValue("symbol_found", !matches.empty());
      w.WriteKeyValue("truncated", false);
      w.BeginArray("files");
      for (const auto& tm : matches) {
        if (total_files >= cap_max_files) {
          truncated = true;
          break;
        }
        w.BeginObject();
        w.WriteKeyValue("uri", tm.uri.c_str());
        w.WriteKeyValue("extraction_mode", "live_scan");
        w.WriteKeyValue("file_status", "live");
        w.WriteKeyValue("content_source", "live_scan");
        uint32_t occ = static_cast<uint32_t>(tm.positions.size());
        if (occ > cap_max_positions) {
          occ = cap_max_positions;
          truncated = true;
        }
        w.WriteKeyValue("occurrence_count", occ);
        if (!files_only) {
          w.BeginArray("positions");
          for (size_t pi = 0; pi < occ; ++pi) {
            w.BeginObject();
            w.WriteKeyValue("line", tm.positions[pi].line);
            w.WriteKeyValue("character", tm.positions[pi].character);
            w.WriteKeyValue("byte_offset", tm.positions[pi].byte_offset);
            if (pi < tm.position_roles.size() && !tm.position_roles[pi].empty()) {
              w.WriteKeyValue("role", tm.position_roles[pi].c_str());
              w.WriteKeyValue("role_confidence", "heuristic");
            }
            w.EndObject();
          }
          w.EndArray();
        }
        w.EndObject();
        ++total_files;
        total_positions += occ;
      }
      w.EndArray();
      if (truncated) {
        w.WriteKeyValue("truncated", true);
      }
      w.EndObject();
      std::cout << w.Str() << "\n";
    } else {
      for (const auto& tm : matches) {
        if (total_files >= cap_max_files) {
          truncated = true;
          break;
        }
        if (files_only) {
          uint32_t occ = static_cast<uint32_t>(tm.positions.size());
          if (occ > cap_max_positions) {
            occ = cap_max_positions;
            truncated = true;
          }
          std::cout << tm.uri << ":" << occ << "\n";
          total_positions += occ;
        } else {
          for (const auto& pos : tm.positions) {
            if (total_positions >= cap_max_positions) {
              truncated = true;
              break;
            }
            std::cout << tm.uri << ":" << pos.line << ":" << term << "\n";
            ++total_positions;
          }
        }
        ++total_files;
      }
    }
  } else {
    // Symbol or auto search
    StringId sid = pool.Intern(term);
    SymbolId sym = index.FindSymbol(sid);
    if (!case_sensitive && sym == 0) {
      std::string lower_term = term;
      std::transform(lower_term.begin(), lower_term.end(), lower_term.begin(),
                     [](unsigned char c) {
                       return static_cast<char>(std::tolower(c));
                     });
      for (auto it = index.begin(); it != index.end(); ++it) {
        SymbolId cand = *it;
        const SymbolEntry* entry = index.GetSymbolEntry(cand);
        if (!entry) continue;
        std::string_view sv = pool.Resolve(entry->string_id);
        std::string lower_sv(sv);
        std::transform(lower_sv.begin(), lower_sv.end(), lower_sv.begin(),
                       [](unsigned char c) {
                         return static_cast<char>(std::tolower(c));
                       });
        if (lower_sv == lower_term) {
          sym = cand;
          break;
        }
      }
    }

    total_symbols = 1;
    uint32_t sym_kind_mask = 0;
    if (sym != 0) {
      const SymbolEntry* sym_entry = index.GetSymbolEntry(sym);
      if (sym_entry) sym_kind_mask = sym_entry->kind_mask;
      if (!SymbolKindMatches(sym_kind_mask, kind)) {
        sym = 0; // kind mismatch -> treat as not found
      }
    }
    if (sym != 0) {
      auto pr = index.GetPostings(sym);
      if (request.json) {
        JsonWriter w;
        w.BeginObject();
        w.WriteKeyValue("type", "result");
        w.WriteKeyValue("request_id", request_id.c_str());
        w.WriteKeyValue("symbol", term.c_str());
        w.WriteKeyValue("kind", kind.c_str());
        w.WriteKeyValue("content_source", content_source.c_str());
        w.WriteKeyValue("symbol_found", true);
        w.WriteRaw(("\"symbol_kind_mask\":" + SymbolKindMaskToJsonArray(sym_kind_mask)).c_str());
        w.WriteKeyValue("truncated", false);
        w.BeginArray("files");
        for (size_t i = 0; i < pr.count; ++i) {
          if (total_files >= cap_max_files) {
            truncated = true;
            break;
          }
          const Posting& p = pr.data[i];
          std::string uri;
          if (have_files_table) {
            uri = GetRelativePath(p.file_id, file_entries, file_strings);
          }
          if (uri.empty()) {
            uri = "file_id_" + std::to_string(p.file_id);
          }
          auto pos_range =
              index.GetPositions(p.positions_begin, p.positions_count);
          uint32_t occ = p.occurrence_count;
          if (occ > cap_max_positions) {
            occ = cap_max_positions;
            truncated = true;
          }
          w.BeginObject();
          w.WriteKeyValue("uri", uri.c_str());
          w.WriteKeyValue("extraction_mode", "indexed");
          w.WriteKeyValue("file_status",
                          index_ready ? "indexed_ready" : "indexed_partial");
          w.WriteKeyValue("content_source", "indexed");
          w.WriteKeyValue("occurrence_count", occ);
          if (!files_only) {
            w.BeginArray("positions");
            for (size_t j = 0; j < occ; ++j) {
              w.BeginObject();
              w.WriteKeyValue("line", pos_range.data[j].line);
              w.WriteKeyValue("character", pos_range.data[j].character);
              w.WriteKeyValue("byte_offset", pos_range.data[j].byte_offset);
              w.EndObject();
            }
            w.EndArray();
          }
          w.EndObject();
          ++total_files;
          total_positions += occ;
        }
        w.EndArray();
        if (truncated) {
          w.WriteKeyValue("truncated", true);
        }
        w.EndObject();
        std::cout << w.Str() << "\n";
      } else {
        for (size_t i = 0; i < pr.count; ++i) {
          if (total_files >= cap_max_files) {
            truncated = true;
            break;
          }
          const Posting& p = pr.data[i];
          std::string uri;
          if (have_files_table) {
            uri = GetRelativePath(p.file_id, file_entries, file_strings);
          }
          if (uri.empty()) {
            uri = "file_id_" + std::to_string(p.file_id);
          }
          if (files_only) {
            uint32_t occ = p.occurrence_count;
            if (occ > cap_max_positions) {
              occ = cap_max_positions;
              truncated = true;
            }
            std::cout << uri << ":" << occ << "\n";
            total_positions += occ;
          } else {
            auto pos_range =
                index.GetPositions(p.positions_begin, p.positions_count);
            for (size_t j = 0; j < pos_range.count; ++j) {
              if (total_positions >= cap_max_positions) {
                truncated = true;
                break;
              }
              std::cout << uri << ":" << pos_range.data[j].line << ":" << term
                        << "\n";
              ++total_positions;
            }
          }
          ++total_files;
        }
      }
    } else {
      if (request.json) {
        JsonWriter w;
        w.BeginObject();
        w.WriteKeyValue("type", "result");
        w.WriteKeyValue("request_id", request_id.c_str());
        w.WriteKeyValue("symbol", term.c_str());
        w.WriteKeyValue("kind", kind.c_str());
        w.WriteKeyValue("content_source", content_source.c_str());
        w.WriteKeyValue("symbol_found", false);
        w.BeginArray("files");
        w.EndArray();
        w.EndObject();
        std::cout << w.Str() << "\n";
      } else {
        std::cout << "Symbol not found: " << term << "\n";
      }
    }
  }

  if (request.json) {
    WriteEndJson(std::cout, total_symbols, total_files, total_positions,
                 request_id.c_str());
  }
  return 0;
}

int RunLs(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  try {
    root = fs::absolute(root).string();
  } catch (...) {
    // keep as-is
  }

  std::string path;
  if (request.path.has_value()) {
    path = (fs::path(root) / request.path.value()).string();
  } else {
    path = root;
  }
  try {
    path = fs::absolute(path).string();
  } catch (...) {
    // keep as-is
  }

  if (!ValidatePathContained(root, path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "path_not_allowed",
                     "Path escapes project root.");
    } else {
      std::cout << "error: path_not_allowed - Path escapes project root.\n";
    }
    return 1;
  }

  std::string loc_dir = (fs::path(root) / ".LOC").string();

  bool json = request.json;
  uint32_t max_depth = request.depth.value_or(std::numeric_limits<uint32_t>::max());
  std::string pattern = request.pattern.value_or("*");
  bool dirs_only = request.dirs_only;
  bool files_only = request.files_only;
  bool flat = request.flat;
  uint32_t limit = request.limit.value_or(std::numeric_limits<uint32_t>::max());

  if (json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "begin");
    w.WriteKeyValue("command", "ls");
    w.WriteKeyValue("path", path.c_str());
    w.EndObject();
    std::cout << w.Str() << "\n";
  }

  uint32_t count = 0;
  try {
    if (flat || max_depth == 0) {
      for (const auto& entry : fs::directory_iterator(
               path, fs::directory_options::skip_permission_denied)) {
        std::string fname = entry.path().filename().string();
        if (entry.is_directory()) {
          if (ShouldSkipDirectoryName(fname)) continue;
          if (entry.path().string().find(loc_dir) != std::string::npos) continue;
        } else {
          if (ShouldSkipFileName(fname)) continue;
        }
        if (dirs_only && !entry.is_directory()) continue;
        if (files_only && !entry.is_regular_file()) continue;
        if (!GlobMatch(pattern, fname)) continue;
        std::string p = entry.path().string();
        if (json) {
          JsonWriter w;
          w.BeginObject();
          w.WriteKeyValue("type", "file");
          w.WriteKeyValue("path", p.c_str());
          w.EndObject();
          std::cout << w.Str() << "\n";
        } else {
          std::cout << p << "\n";
        }
        if (++count >= limit) break;
      }
    } else {
      for (auto it = fs::recursive_directory_iterator(
               path, fs::directory_options::skip_permission_denied);
           it != fs::recursive_directory_iterator(); ++it) {
        uint32_t depth = static_cast<uint32_t>(it.depth());
        std::string fname = it->path().filename().string();
        if (it->is_directory()) {
          if (ShouldSkipDirectoryName(fname)) {
            it.disable_recursion_pending();
            continue;
          }
          if (it->path().string().find(loc_dir) != std::string::npos) {
            it.disable_recursion_pending();
            continue;
          }
          if (depth >= max_depth) {
            it.disable_recursion_pending();
          }
        } else {
          if (ShouldSkipFileName(fname)) continue;
        }
        if (dirs_only && !it->is_directory()) continue;
        if (files_only && !it->is_regular_file()) continue;
        if (!GlobMatch(pattern, fname)) continue;
        std::string p = it->path().string();
        if (json) {
          JsonWriter w;
          w.BeginObject();
          w.WriteKeyValue("type", "file");
          w.WriteKeyValue("path", p.c_str());
          w.EndObject();
          std::cout << w.Str() << "\n";
        } else {
          std::cout << p << "\n";
        }
        if (++count >= limit) break;
      }
    }
  } catch (const std::exception&) {
    // ignore
  }

  if (json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "end");
    w.WriteKeyValue("count", count);
    w.EndObject();
    std::cout << w.Str() << "\n";
  }
  return 0;
}

int RunRead(const AgentRequest& request) {
  if (!request.file.has_value()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not specified. Use --file <path>.");
    } else {
      std::cout << "error: invalid_read_request - File not specified. Use --file <path>.\n";
    }
    return 1;
  }

  std::string root = request.root.value_or(".");
  try {
    root = fs::absolute(root).string();
  } catch (...) {
    // keep as-is
  }

  std::string path = (fs::path(root) / request.file.value()).string();
  try {
    path = fs::absolute(path).string();
  } catch (...) {
    // keep as-is
  }

  if (!ValidatePathContained(root, path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "path_not_allowed",
                     "Path escapes project root.");
    } else {
      std::cout << "error: path_not_allowed - Path escapes project root.\n";
    }
    return 1;
  }

  constexpr size_t kMaxReadBytes = 100ULL * 1024 * 1024;  // 100 MB
  std::string content;
  if (!ReadFileToStringWithCap(path, content, kMaxReadBytes)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found, unreadable, or exceeds size cap.");
    } else {
      std::cout << "error: invalid_read_request - File not found, unreadable, "
                   "or exceeds size cap.\n";
    }
    return 1;
  }

  uint64_t live_hash = ComputeFnv1aHash(content);
  uint64_t file_size = static_cast<uint64_t>(content.size());

  std::string output;
  bool truncated = false;
  bool used_lines = false;
  uint32_t lines_start = 1;
  uint32_t lines_end = 0;
  uint64_t bytes_start = 0;
  uint64_t bytes_end = file_size;

  if (request.read_options.has_value()) {
    const auto& ro = request.read_options.value();
    if (ro.lines_start.has_value() || ro.lines_end.has_value()) {
      used_lines = true;
      if (ro.lines_start.has_value()) lines_start = ro.lines_start.value();
      if (ro.lines_end.has_value()) lines_end = ro.lines_end.value();
    } else if (ro.bytes_start.has_value() || ro.bytes_end.has_value()) {
      bytes_start = ro.bytes_start.value_or(0);
      bytes_end = ro.bytes_end.value_or(file_size);
      if (bytes_start > file_size) bytes_start = file_size;
      if (bytes_end > file_size) bytes_end = file_size;
      if (bytes_end < bytes_start) bytes_end = bytes_start;
      output = content.substr(static_cast<size_t>(bytes_start),
                              static_cast<size_t>(bytes_end - bytes_start));
    }
  }

  if (!used_lines) {
    output = content;
  } else {
    std::vector<std::string> lines;
    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
      lines.push_back(line);
    }
    if (lines_end == 0 || lines_end > lines.size()) {
      lines_end = static_cast<uint32_t>(lines.size());
    }
    if (lines_start == 0) lines_start = 1;
    std::ostringstream oss;
    for (uint32_t i = lines_start; i <= lines_end && i <= lines.size(); ++i) {
      if (i > lines_start) oss << "\n";
      oss << lines[i - 1];
    }
    output = oss.str();
    bytes_start = 0;
    bytes_end = static_cast<uint64_t>(output.size());
  }

  // Apply max-tokens / max-bytes truncation
  if (request.read_options.has_value()) {
    const auto& ro = request.read_options.value();
    uint32_t max_tokens = ro.max_tokens.value_or(std::numeric_limits<uint32_t>::max());
    uint32_t max_bytes = ro.max_bytes.value_or(std::numeric_limits<uint32_t>::max());
    uint32_t effective_limit = std::numeric_limits<uint32_t>::max();
    if (max_bytes != std::numeric_limits<uint32_t>::max())
      effective_limit = max_bytes;
    if (max_tokens != std::numeric_limits<uint32_t>::max()) {
      uint32_t token_bytes = max_tokens * 4;
      if (token_bytes < effective_limit) effective_limit = token_bytes;
    }
    if (effective_limit != std::numeric_limits<uint32_t>::max() &&
        output.size() > effective_limit) {
      output.resize(effective_limit);
      truncated = true;
    }
  }

  uint64_t slice_hash = ComputeFnv1aHash(output);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "read");
    w.WriteKeyValue("uri", path.c_str());
    w.WriteKeyValue("file_size", file_size);
    w.WriteKeyValue("content_source", "live_read");
    w.WriteKeyValue("live_hash", live_hash);
    WriteEscapedKeyValue(w, "content", output);
    w.WriteKeyValue("hash", slice_hash);
    w.WriteKeyValue("truncated", truncated);
    w.BeginObject("returned_range");
    if (used_lines) {
      w.WriteKeyValue("lines_start", lines_start);
      w.WriteKeyValue("lines_end", lines_end);
    } else {
      w.WriteKeyValue("bytes_start", bytes_start);
      w.WriteKeyValue("bytes_end", bytes_end);
    }
    w.EndObject();
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    std::cout << output;
  }
  return 0;
}

int RunOutline(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  try {
    root = fs::absolute(root).string();
  } catch (...) {
    // keep as-is
  }

  if (!request.file.has_value()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not specified. Use --file <path>.");
    } else {
      std::cout << "error: invalid_read_request - File not specified. Use --file <path>.\n";
    }
    return 1;
  }

  std::string path = (fs::path(root) / request.file.value()).string();
  try {
    path = fs::absolute(path).string();
  } catch (...) {
    // keep as-is
  }

  if (!ValidatePathContained(root, path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "path_not_allowed",
                     "Path escapes project root.");
    } else {
      std::cout << "error: path_not_allowed - Path escapes project root.\n";
    }
    return 1;
  }
  std::string content;
  if (!ReadFileToString(path, content)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found or unreadable.");
    } else {
      std::cout << "error: invalid_read_request - File not found or unreadable.\n";
    }
    return 1;
  }

  std::string ext = fs::path(path).extension().string();
  uint32_t lang = DetectLanguageIdByExt(ext);

  std::vector<OutlineEntry> entries;
  ExtractOutlineFromContent(content, lang, entries);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "outline");
    w.WriteKeyValue("uri", path.c_str());
    w.BeginArray("signatures");
    for (const auto& e : entries) {
      w.BeginObject();
      w.WriteKeyValue("text", e.text.c_str());
      w.WriteKeyValue("line", e.line);
      w.WriteKeyValue("kind", e.kind_mask == kOutlineFunction ? "function"
                               : e.kind_mask == kOutlineClass  ? "class"
                                                               : "other");
      w.EndObject();
    }
    w.EndArray();
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    for (const auto& e : entries) {
      std::cout << e.line << ": " << e.text << "\n";
    }
  }
  return 0;
}

int RunScope(const AgentRequest& request) {
  if (!request.scope_id.has_value()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "Scope ID required. Use --scope-id <id>.");
    } else {
      std::cout << "error: invalid_read_request - Scope ID required. Use --scope-id <id>.\n";
    }
    return 1;
  }

  std::string scope_id = request.scope_id.value();
  std::regex scope_re(R"(scope:(\d+):(\d+):(\d+))");
  std::smatch m;
  if (!std::regex_match(scope_id, m, scope_re)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "Invalid scope ID format.");
    } else {
      std::cout << "error: invalid_read_request - Invalid scope ID format.\n";
    }
    return 1;
  }

  FileId file_id = static_cast<FileId>(
      std::strtoull(m[1].str().c_str(), nullptr, 10));
  uint32_t start_line = static_cast<uint32_t>(
      std::strtoull(m[2].str().c_str(), nullptr, 10));
  uint32_t end_line = static_cast<uint32_t>(
      std::strtoull(m[3].str().c_str(), nullptr, 10));

  std::string root = request.root.has_value() ? request.root.value() : ".";
  std::string loc_dir = (fs::path(root) / ".LOC").string();
  std::string files_path = (fs::path(loc_dir) / kFilesFileName).string();
  std::vector<FileEntry> file_entries;
  std::string file_strings;
  std::string relative_path;
  if (LoadFilesTable(files_path, file_entries, file_strings)) {
    relative_path = GetRelativePath(file_id, file_entries, file_strings);
  }

  std::string file_path;
  if (!relative_path.empty()) {
    file_path = (fs::path(root) / relative_path).string();
  }

  if (file_path.empty() || !fs::exists(file_path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found or unreadable.");
    } else {
      std::cout << "error: invalid_read_request - File not found or unreadable.\n";
    }
    return 1;
  }

  if (!ValidatePathContained(root, file_path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "path_not_allowed",
                     "Path escapes project root.");
    } else {
      std::cout << "error: path_not_allowed - Path escapes project root.\n";
    }
    return 1;
  }

  constexpr size_t kMaxReadBytes = 100ULL * 1024 * 1024;
  std::string content;
  if (!ReadFileToStringWithCap(file_path, content, kMaxReadBytes)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found, unreadable, or exceeds size cap.");
    } else {
      std::cout << "error: invalid_read_request - File not found, unreadable, "
                   "or exceeds size cap.\n";
    }
    return 1;
  }

  uint64_t live_hash = ComputeFnv1aHash(content);

  std::vector<std::string> lines;
  std::istringstream iss(content);
  std::string line;
  while (std::getline(iss, line)) {
    lines.push_back(line);
  }

  if (start_line == 0) start_line = 1;
  if (end_line == 0 || end_line > lines.size()) {
    end_line = static_cast<uint32_t>(lines.size());
  }
  if (end_line < start_line) end_line = start_line;

  std::ostringstream oss;
  for (uint32_t i = start_line; i <= end_line && i <= lines.size(); ++i) {
    if (i > start_line) oss << "\n";
    oss << lines[i - 1];
  }
  std::string output = oss.str();

  bool truncated = false;
  if (request.read_options.has_value()) {
    const auto& ro = request.read_options.value();
    uint32_t max_tokens = ro.max_tokens.value_or(std::numeric_limits<uint32_t>::max());
    uint32_t max_bytes = ro.max_bytes.value_or(std::numeric_limits<uint32_t>::max());
    uint32_t effective_limit = std::numeric_limits<uint32_t>::max();
    if (max_bytes != std::numeric_limits<uint32_t>::max())
      effective_limit = max_bytes;
    if (max_tokens != std::numeric_limits<uint32_t>::max()) {
      uint32_t token_bytes = max_tokens * 4;
      if (token_bytes < effective_limit) effective_limit = token_bytes;
    }
    if (effective_limit != std::numeric_limits<uint32_t>::max() &&
        output.size() > effective_limit) {
      output.resize(effective_limit);
      truncated = true;
    }
  }

  uint64_t slice_hash = ComputeFnv1aHash(output);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "scope");
    w.WriteKeyValue("scope_id", scope_id.c_str());
    w.WriteKeyValue("uri", file_path.c_str());
    w.WriteKeyValue("live_hash", live_hash);
    WriteEscapedKeyValue(w, "content", output);
    w.WriteKeyValue("hash", slice_hash);
    w.WriteKeyValue("truncated", truncated);
    w.WriteKeyValue("lines_start", start_line);
    w.WriteKeyValue("lines_end", end_line);
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    std::cout << output;
  }
  return 0;
}

int RunCheck(const AgentRequest& request) {
  std::string path = request.root.value_or(".");
  try {
    path = fs::absolute(path).string();
  } catch (...) {
    // keep as-is
  }

  std::string loc_dir = (fs::path(path) / ".LOC").string();
  std::string manifest_path = (fs::path(loc_dir) / kManifestFileName).string();

  bool has_loc = fs::exists(loc_dir) && fs::is_directory(loc_dir);
  bool has_manifest = fs::exists(manifest_path);

  ParsedManifest pm;
  bool parsed = false;
  if (has_manifest) {
    std::string text;
    if (ReadFileToString(manifest_path, text)) {
      parsed = ParseManifestJson(text, pm);
    }
  }

  uint64_t index_age_seconds = 0;
  if (parsed && pm.index_build_time_ns > 0) {
    auto now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t diff = (now_ns - static_cast<int64_t>(pm.index_build_time_ns)) / 1000000000LL;
    if (diff > 0) index_age_seconds = static_cast<uint64_t>(diff);
  }
  bool service_running = IsServiceRunning(path);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "check");
    w.WriteKeyValue("has_loc", has_loc);
    w.WriteKeyValue("has_manifest", has_manifest);
    w.WriteKeyValue("index_state", parsed ? pm.index_state.c_str() : "unknown");
    w.WriteKeyValue("watcher_health_state",
                    parsed ? pm.watcher_health_state.c_str() : "unknown");
    if (request.stats || !request.index_age) {
      w.WriteKeyValue("source_file_count", pm.source_file_count);
      w.WriteKeyValue("skipped_file_count", pm.skipped_file_count);
      w.WriteKeyValue("dirty_path_count_estimate", pm.dirty_path_count_estimate);
      w.WriteKeyValue("index_generation",
                      static_cast<uint64_t>(pm.index_generation));
      w.WriteKeyValue("schema_version_major", pm.schema_version_major);
      w.WriteKeyValue("schema_version_minor", pm.schema_version_minor);
    }
    if (request.index_age || request.stats) {
      w.WriteKeyValue("index_age_seconds", index_age_seconds);
    }
    if (request.service_status || request.stats) {
      w.WriteKeyValue("service_running", service_running);
    }
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    std::cout << "check: " << path << "\n";
    std::cout << "  .LOC exists: " << (has_loc ? "yes" : "no") << "\n";
    std::cout << "  manifest exists: " << (has_manifest ? "yes" : "no") << "\n";
    if (parsed) {
      std::cout << "  index_state: " << pm.index_state << "\n";
      std::cout << "  watcher_health_state: " << pm.watcher_health_state
                << "\n";
      if (request.stats || !request.index_age) {
        std::cout << "  source_file_count: " << pm.source_file_count << "\n";
        std::cout << "  skipped_file_count: " << pm.skipped_file_count << "\n";
        std::cout << "  index_generation: " << pm.index_generation << "\n";
      }
      if (request.index_age || request.stats) {
        std::cout << "  index_age_seconds: " << index_age_seconds << "\n";
      }
      if (request.service_status || request.stats) {
        std::cout << "  service_running: " << (service_running ? "yes" : "no") << "\n";
      }
    }
  }
  return 0;
}

int RunIndex(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  try {
    root = fs::absolute(root).string();
  } catch (...) {
    // keep as-is
  }

  IndexBuilder::Options opts;
  opts.root_path = root;
  IndexBuilder builder(opts);
  auto result = builder.BuildFull();

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "index");
    w.WriteKeyValue("success", result.success);
    if (!result.success) {
      w.WriteKeyValue("error", result.error_message.c_str());
    } else {
      w.WriteKeyValue("index_state",
                      result.manifest.index_state == IndexState::kReady
                          ? "ready"
                          : "building");
      w.WriteKeyValue("source_file_count", result.manifest.source_file_count);
      w.WriteKeyValue("skipped_file_count", result.manifest.skipped_file_count);
    }
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    if (result.success) {
      std::cout << "Index built successfully.\n";
      std::cout << "  source files: " << result.manifest.source_file_count
                << "\n";
      std::cout << "  skipped files: " << result.manifest.skipped_file_count
                << "\n";
    } else {
      std::cout << "Index build failed: " << result.error_message << "\n";
    }
  }
  return result.success ? 0 : 1;
}

int RunHelp(const AgentRequest& /*request*/) {
  std::cout <<
      "loc --agent:<command> [options...]\n"
      "\n"
      "Commands:\n"
      "  --agent:query --term <term> --root <path> [query-options]\n"
      "  --agent:query --terms-file <file> --root <path> [query-options]\n"
      "  --agent:ls --root <path> [--path <path>] [ls-options]\n"
      "  --agent:tree --root <path> [--path <path>] [tree-options]\n"
      "  --agent:outline --root <path> --file <file> [outline-options]\n"
      "  --agent:read --root <path> --file <file> [read-options]\n"
      "  --agent:scope --root <path> --scope-id <id> [read-options]\n"
      "  --agent:check --root <path> [check-options]\n"
      "  --agent:complete --partial <text> --root <path> [complete-options]\n"
      "  --agent:index --root <path> [index-options]\n"
      "  --agent:quit [--json]\n"
      "  --agent:help\n"
      "\n"
      "Query options:\n"
      "  --term <term>       Query term (repeatable)\n"
      "  --terms-file <file> File with query terms\n"
      "  --kind auto|symbol|text|file|function|variable|class\n"
      "  --role all|definition|assignment|read\n"
      "  --context [N]       Context lines (default 2)\n"
      "  --scope none|function|class|block|auto\n"
      "  --block-levels N\n"
      "  --case-sensitive\n"
      "  --files             File-only output\n"
      "\n"
      "Read options:\n"
      "  --lines A:B         Line range\n"
      "  --bytes A:B         Byte range\n"
      "  --max-tokens N\n"
      "  --max-bytes N\n"
      "\n"
      "Common flags:\n"
      "  --json              Output NDJSON\n"
      "  --limit N           Limit results\n"
      "  --depth N           Directory depth limit\n"
      "  --pattern <glob>    Glob pattern\n"
      "  --readiness <p>     build_if_missing|wait_for_ready|repair_if_needed|"
      "require_ready\n"
      "  --verify-live <p>   none|stat|file\n";
  return 0;
}

int RunTree(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  try { root = fs::absolute(root).string(); } catch (...) {}
  std::string path;
  if (request.path.has_value()) {
    path = (fs::path(root) / request.path.value()).string();
  } else {
    path = root;
  }
  try { path = fs::absolute(path).string(); } catch (...) {}

  if (!ValidatePathContained(root, path)) {
    if (request.json) {
      WriteErrorJson(std::cout, "path_not_allowed",
                     "Path escapes project root.");
    } else {
      std::cout << "error: path_not_allowed - Path escapes project root.\n";
    }
    return 1;
  }

  bool json = request.json;
  uint32_t max_depth = request.depth.value_or(std::numeric_limits<uint32_t>::max());
  bool flat = request.flat;
  uint32_t limit = request.limit.value_or(std::numeric_limits<uint32_t>::max());
  std::string loc_dir = (fs::path(root) / ".LOC").string();

  if (json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "begin");
    w.WriteKeyValue("command", "tree");
    w.WriteKeyValue("path", path.c_str());
    w.EndObject();
    std::cout << w.Str() << "\n";
  }

  uint32_t count = 0;
  try {
    if (flat || max_depth == 0) {
      for (const auto& entry : fs::directory_iterator(
               path, fs::directory_options::skip_permission_denied)) {
        std::string fname = entry.path().filename().string();
        if (entry.is_directory()) {
          if (ShouldSkipDirectoryName(fname)) continue;
          if (entry.path().string().find(loc_dir) != std::string::npos) continue;
        } else {
          if (ShouldSkipFileName(fname)) continue;
        }
        if (json) {
          JsonWriter w;
          w.BeginObject();
          w.WriteKeyValue("type", "file");
          w.WriteKeyValue("path", entry.path().string().c_str());
          w.WriteKeyValue("depth", 0U);
          w.EndObject();
          std::cout << w.Str() << "\n";
        } else {
          std::cout << entry.path().string() << "\n";
        }
        if (++count >= limit) break;
      }
    } else {
      for (auto it = fs::recursive_directory_iterator(
               path, fs::directory_options::skip_permission_denied);
           it != fs::recursive_directory_iterator(); ++it) {
        uint32_t depth = static_cast<uint32_t>(it.depth());
        std::string fname = it->path().filename().string();
        if (it->is_directory()) {
          if (ShouldSkipDirectoryName(fname)) {
            it.disable_recursion_pending();
            continue;
          }
          if (it->path().string().find(loc_dir) != std::string::npos) {
            it.disable_recursion_pending();
            continue;
          }
          if (depth >= max_depth) {
            it.disable_recursion_pending();
          }
        } else {
          if (ShouldSkipFileName(fname)) continue;
        }
        if (json) {
          JsonWriter w;
          w.BeginObject();
          w.WriteKeyValue("type", "file");
          w.WriteKeyValue("path", it->path().string().c_str());
          w.WriteKeyValue("depth", depth);
          w.EndObject();
          std::cout << w.Str() << "\n";
        } else {
          std::cout << std::string(depth * 2, ' ') << fname << "\n";
        }
        if (++count >= limit) break;
      }
    }
  } catch (const std::exception&) {
    // ignore
  }

  if (json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "end");
    w.WriteKeyValue("count", count);
    w.EndObject();
    std::cout << w.Str() << "\n";
  }
  return 0;
}

int RunComplete(const AgentRequest& request) {
  if (!request.partial.has_value()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_request",
                     "No partial term provided. Use --partial <text>.");
    } else {
      std::cout << "error: invalid_request - No partial term provided. Use --partial <text>.\n";
    }
    return 1;
  }

  std::string partial = request.partial.value();
  std::string root = request.root.value_or(".");
  try { root = fs::absolute(root).string(); } catch (...) {}

  bool json = request.json;
  uint32_t limit = request.limit.value_or(20);
  std::string kind = request.complete_kind.value_or("auto");

  std::vector<std::string> candidates;

  // filesystem-based candidates
  if (kind == "auto" || kind == "file") {
    try {
      fs::path search_dir = fs::path(root);
      std::string pattern = partial + "*";
      if (fs::exists(search_dir)) {
        for (const auto& entry : fs::directory_iterator(
                 search_dir, fs::directory_options::skip_permission_denied)) {
          std::string fname = entry.path().filename().string();
          if (GlobMatch(pattern, fname)) {
            candidates.push_back(fname);
            if (candidates.size() >= limit) break;
          }
        }
      }
    } catch (const std::exception&) {
      // ignore
    }
  }

  bool truncated = false;
  if (candidates.size() > limit) {
    candidates.resize(limit);
    truncated = true;
  }

  if (json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "result");
    w.WriteKeyValue("partial", partial.c_str());
    w.WriteKeyValue("truncated", truncated);
    w.BeginArray("candidates");
    for (const auto& c : candidates) {
      w.BeginObject();
      w.WriteKeyValue("label", c.c_str());
      w.WriteKeyValue("kind", "file");
      w.EndObject();
    }
    w.EndArray();
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    for (const auto& c : candidates) {
      std::cout << c << "\n";
    }
  }
  return 0;
}

int RunQuit(const AgentRequest& request) {
  if (request.json) {
    WriteErrorJson(std::cout, "not_implemented",
                   "quit is only available in service mode.");
  } else {
    std::cout << "quit is only available in service mode.\n";
  }
  return 1;
}

int RunStub(const AgentRequest& request, const char* name) {
  if (request.json) {
    WriteErrorJson(std::cout, "not_implemented",
                   (std::string(name) + " is not implemented.").c_str());
  } else {
    std::cout << name << " is not implemented.\n";
  }
  return 1;
}

}  // namespace

// -------------------------------------------------------------------
// Public API
// -------------------------------------------------------------------

bool ParseAgentRequest(int argc, char* argv[], AgentRequest& out) {
  out = AgentRequest();
  int cmd_idx = -1;
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (StartsWith(arg, "--agent:")) {
      cmd_idx = i;
      break;
    }
  }
  if (cmd_idx < 0) {
    return false;
  }

  {
    std::string raw = argv[cmd_idx];
    size_t pos = raw.find(':');
    if (pos == std::string::npos) return false;
    std::string name = raw.substr(pos + 1);
    if (name == "query") out.command = AgentCommand::query;
    else if (name == "ls") out.command = AgentCommand::ls;
    else if (name == "tree") out.command = AgentCommand::tree;
    else if (name == "check") out.command = AgentCommand::check;
    else if (name == "complete") out.command = AgentCommand::complete;
    else if (name == "help") out.command = AgentCommand::help;
    else if (name == "quit") out.command = AgentCommand::quit;
    else if (name == "outline") out.command = AgentCommand::outline;
    else if (name == "read") out.command = AgentCommand::read;
    else if (name == "scope") out.command = AgentCommand::scope;
    else if (name == "index") out.command = AgentCommand::index;
    else return false;
  }

  // Parse flags. Reject all positional arguments after --agent:<cmd>.
  for (int i = cmd_idx + 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (!StartsWith(arg, "--")) {
      return false;
    }

    if (arg == "--json") {
      out.json = true;
    } else if (arg == "--case-sensitive") {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      out.query_options->case_sensitive = true;
    } else if (arg == "--dedupe-surrounding") {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      out.query_options->dedupe_surrounding = true;
    } else if (arg == "--index-age") {
      out.index_age = true;
    } else if (arg == "--stats") {
      out.stats = true;
    } else if (arg == "--service-status") {
      out.service_status = true;
    } else if (arg == "--full") {
      out.full = true;
    } else if (arg == "--incremental") {
      out.incremental = true;
    } else if (arg == "--dirs-only") {
      out.dirs_only = true;
    } else if (arg == "--files-only" || arg == "--files") {
      out.files_only = true;
    } else if (arg == "--flat") {
      out.flat = true;
    } else if (arg == "--symbols") {
      out.symbols = true;
    } else if (arg == "--signatures") {
      out.signatures = true;
    } else if (arg == "--kind" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidAgentQueryKind(value)) return false;
      out.query_options->kind = value;
    } else if (arg == "--role" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidAgentRole(value)) return false;
      out.query_options->role = value;
    } else if (arg == "--context") {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      if (i + 1 < argc && argv[i + 1][0] != '-') {
        uint32_t v = 0;
        if (!TryParseUint32(argv[++i], v)) return false;
        out.query_options->context_before = v;
        out.query_options->context_after = v;
      } else {
        out.query_options->context_before = 2;
        out.query_options->context_after = 2;
      }
    } else if (arg == "--scope" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidSurroundingCodeMode(value)) return false;
      out.query_options->surrounding_code = value;
    } else if (arg == "--block-levels" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      out.query_options->block_levels = v;
    } else if (arg == "--limit" && i + 1 < argc) {
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      out.limit = v;
    } else if (arg == "--depth" && i + 1 < argc) {
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      out.depth = v;
    } else if (arg == "--pattern" && i + 1 < argc) {
      out.pattern = argv[++i];
    } else if (arg == "--root" && i + 1 < argc) {
      out.root = argv[++i];
    } else if (arg == "--term" && i + 1 < argc) {
      out.terms.push_back(argv[++i]);
    } else if (arg == "--terms-file" && i + 1 < argc) {
      out.terms_file = argv[++i];
    } else if (arg == "--path" && i + 1 < argc) {
      out.path = argv[++i];
    } else if (arg == "--file" && i + 1 < argc) {
      out.file = argv[++i];
    } else if (arg == "--scope-id" && i + 1 < argc) {
      out.scope_id = argv[++i];
    } else if (arg == "--partial" && i + 1 < argc) {
      out.partial = argv[++i];
    } else if (arg == "--lines" && i + 1 < argc) {
      if (!out.read_options.has_value()) out.read_options = AgentReadOptions();
      std::string val = argv[++i];
      size_t colon = val.find(':');
      if (colon == std::string::npos) return false;
      uint32_t a = 0, b = 0;
      if (!TryParseUint32(val.substr(0, colon).c_str(), a)) return false;
      if (!TryParseUint32(val.substr(colon + 1).c_str(), b)) return false;
      out.read_options->lines_start = a;
      out.read_options->lines_end = b;
    } else if (arg == "--bytes" && i + 1 < argc) {
      if (!out.read_options.has_value()) out.read_options = AgentReadOptions();
      std::string val = argv[++i];
      size_t colon = val.find(':');
      if (colon == std::string::npos) return false;
      uint64_t a = 0, b = 0;
      if (!TryParseUint64(val.substr(0, colon).c_str(), a)) return false;
      if (!TryParseUint64(val.substr(colon + 1).c_str(), b)) return false;
      out.read_options->bytes_start = a;
      out.read_options->bytes_end = b;
    } else if (arg == "--max-tokens" && i + 1 < argc) {
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      if (out.command == AgentCommand::query) {
        if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
        out.query_options->max_tokens = v;
      } else {
        if (!out.read_options.has_value()) out.read_options = AgentReadOptions();
        out.read_options->max_tokens = v;
      }
    } else if (arg == "--max-bytes" && i + 1 < argc) {
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      if (out.command == AgentCommand::query) {
        if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
        out.query_options->max_bytes = v;
      } else {
        if (!out.read_options.has_value()) out.read_options = AgentReadOptions();
        out.read_options->max_bytes = v;
      }
    } else if (arg == "--context-before" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      out.query_options->context_before = v;
    } else if (arg == "--context-after" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      uint32_t v = 0;
      if (!TryParseUint32(argv[++i], v)) return false;
      out.query_options->context_after = v;
    } else if (arg == "--surrounding-code" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidSurroundingCodeMode(value)) return false;
      out.query_options->surrounding_code = value;
    } else if (arg == "--readiness" && i + 1 < argc) {
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidReadinessPolicy(value)) return false;
      out.readiness_policy = ParseReadinessPolicy(value);
    } else if (arg == "--verify-live" && i + 1 < argc) {
      std::string value = ToLowerAscii(argv[++i]);
      if (!IsValidVerificationPolicy(value)) return false;
      out.verification_policy = ParseVerificationPolicy(value);
    } else {
      // Unknown flag
      return false;
    }
  }

  // Every project-scoped command MUST have --root.
  if (out.command != AgentCommand::help && out.command != AgentCommand::quit) {
    if (!out.root.has_value()) return false;
  }

  // Normalize and contain --path and --file under --root.
  if (out.root.has_value()) {
    if (out.path.has_value()) {
      std::string full = (fs::path(out.root.value()) / out.path.value()).string();
      if (!ValidatePathContained(out.root.value(), full)) return false;
    }
    if (out.file.has_value()) {
      std::string full = (fs::path(out.root.value()) / out.file.value()).string();
      if (!ValidatePathContained(out.root.value(), full)) return false;
    }
  }

  return true;
}

int ExecuteAgentRequest(const AgentRequest& request) {
  switch (request.command) {
    case AgentCommand::query:    return RunQuery(request);
    case AgentCommand::ls:       return RunLs(request);
    case AgentCommand::tree:     return RunTree(request);
    case AgentCommand::check:    return RunCheck(request);
    case AgentCommand::complete: return RunComplete(request);
    case AgentCommand::help:     return RunHelp(request);
    case AgentCommand::quit:     return RunQuit(request);
    case AgentCommand::outline:  return RunOutline(request);
    case AgentCommand::read:     return RunRead(request);
    case AgentCommand::scope:    return RunScope(request);
    case AgentCommand::index:    return RunIndex(request);
  }
  return 1;
}

int ExecuteAgentRequest(const AgentRequest& request, std::ostream& out) {
  static std::mutex cout_redirect_mutex;
  std::lock_guard<std::mutex> lock(cout_redirect_mutex);
  std::streambuf* old_buf = std::cout.rdbuf();
  std::cout.rdbuf(out.rdbuf());
  int code = ExecuteAgentRequest(request);
  std::cout.rdbuf(old_buf);
  return code;
}

static std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 2);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[7];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

static std::string SerializeAgentRequest(const AgentRequest& req) {
  std::ostringstream oss;
  oss << "{\"version\":\"1\",\"request_id\":\"1\",\"command\":\"";
  switch (req.command) {
    case AgentCommand::query:    oss << "query";    break;
    case AgentCommand::ls:       oss << "ls";       break;
    case AgentCommand::tree:     oss << "tree";     break;
    case AgentCommand::check:    oss << "check";    break;
    case AgentCommand::complete: oss << "complete"; break;
    case AgentCommand::help:     oss << "help";     break;
    case AgentCommand::quit:     oss << "quit";     break;
    case AgentCommand::outline:  oss << "outline";  break;
    case AgentCommand::read:     oss << "read";     break;
    case AgentCommand::scope:    oss << "scope";    break;
    case AgentCommand::index:    oss << "index";    break;
  }
  oss << "\",\"payload\":{";

  bool first = true;
  auto comma = [&]() {
    if (!first) oss << ",";
    first = false;
  };

  if (!req.terms.empty()) {
    comma();
    oss << "\"terms\":[";
    for (size_t i = 0; i < req.terms.size(); ++i) {
      if (i > 0) oss << ",";
      oss << "\"" << JsonEscape(req.terms[i]) << "\"";
    }
    oss << "]";
  }
  if (req.terms_file.has_value()) { comma(); oss << "\"terms_file\":\"" << JsonEscape(req.terms_file.value()) << "\""; }
  if (req.file.has_value()) { comma(); oss << "\"file\":\"" << JsonEscape(req.file.value()) << "\""; }
  if (req.path.has_value()) { comma(); oss << "\"path\":\"" << JsonEscape(req.path.value()) << "\""; }
  if (req.scope_id.has_value()) { comma(); oss << "\"scope_id\":\"" << JsonEscape(req.scope_id.value()) << "\""; }
  if (req.partial.has_value()) { comma(); oss << "\"partial\":\"" << JsonEscape(req.partial.value()) << "\""; }

  if (req.json) { comma(); oss << "\"json\":true"; }
  if (req.root.has_value()) { comma(); oss << "\"root\":\"" << JsonEscape(req.root.value()) << "\""; }
  if (req.limit.has_value()) { comma(); oss << "\"limit\":" << req.limit.value(); }
  if (req.depth.has_value()) { comma(); oss << "\"depth\":" << req.depth.value(); }
  if (req.pattern.has_value()) { comma(); oss << "\"pattern\":\"" << JsonEscape(req.pattern.value()) << "\""; }
  if (req.dirs_only) { comma(); oss << "\"dirs_only\":true"; }
  if (req.files_only) { comma(); oss << "\"files_only\":true"; }
  if (req.flat) { comma(); oss << "\"flat\":true"; }
  if (req.symbols) { comma(); oss << "\"symbols\":true"; }
  if (req.signatures) { comma(); oss << "\"signatures\":true"; }
  if (req.full) { comma(); oss << "\"full\":true"; }
  if (req.incremental) { comma(); oss << "\"incremental\":true"; }
  if (req.index_age) { comma(); oss << "\"index_age\":true"; }
  if (req.stats) { comma(); oss << "\"stats\":true"; }
  if (req.service_status) { comma(); oss << "\"service_status\":true"; }

  if (req.readiness_policy != ReadinessPolicy::wait_for_ready) {
    comma();
    oss << "\"readiness\":\"";
    switch (req.readiness_policy) {
      case ReadinessPolicy::build_if_missing:  oss << "build_if_missing";  break;
      case ReadinessPolicy::wait_for_ready:    oss << "wait_for_ready";    break;
      case ReadinessPolicy::repair_if_needed:  oss << "repair_if_needed";  break;
      case ReadinessPolicy::require_ready:     oss << "require_ready";     break;
    }
    oss << "\"";
  }

  if (req.verification_policy != VerificationPolicy::none) {
    comma();
    oss << "\"verify\":\"";
    switch (req.verification_policy) {
      case VerificationPolicy::none: oss << "none"; break;
      case VerificationPolicy::stat: oss << "stat"; break;
      case VerificationPolicy::file: oss << "file"; break;
    }
    oss << "\"";
  }

  if (req.query_options.has_value()) {
    const auto& qo = req.query_options.value();
    if (qo.kind.has_value()) { comma(); oss << "\"kind\":\"" << JsonEscape(qo.kind.value()) << "\""; }
    if (qo.role.has_value()) { comma(); oss << "\"role\":\"" << JsonEscape(qo.role.value()) << "\""; }
    if (qo.case_sensitive) { comma(); oss << "\"case_sensitive\":true"; }
    if (qo.dedupe_surrounding) { comma(); oss << "\"dedupe_surrounding\":true"; }
    if (qo.max_files_per_symbol.has_value()) { comma(); oss << "\"max_files_per_symbol\":" << qo.max_files_per_symbol.value(); }
    if (qo.max_positions_per_file.has_value()) { comma(); oss << "\"max_positions_per_file\":" << qo.max_positions_per_file.value(); }
    if (qo.max_tokens.has_value()) { comma(); oss << "\"max_tokens\":" << qo.max_tokens.value(); }
    if (qo.max_bytes.has_value()) { comma(); oss << "\"max_bytes\":" << qo.max_bytes.value(); }
    if (qo.context_before.has_value()) { comma(); oss << "\"context_before\":" << qo.context_before.value(); }
    if (qo.context_after.has_value()) { comma(); oss << "\"context_after\":" << qo.context_after.value(); }
    if (qo.surrounding_code.has_value()) { comma(); oss << "\"surrounding_code\":\"" << JsonEscape(qo.surrounding_code.value()) << "\""; }
  }

  if (req.read_options.has_value()) {
    const auto& ro = req.read_options.value();
    if (ro.lines_start.has_value()) { comma(); oss << "\"lines_start\":" << ro.lines_start.value(); }
    if (ro.lines_end.has_value()) { comma(); oss << "\"lines_end\":" << ro.lines_end.value(); }
    if (ro.bytes_start.has_value()) { comma(); oss << "\"bytes_start\":" << ro.bytes_start.value(); }
    if (ro.bytes_end.has_value()) { comma(); oss << "\"bytes_end\":" << ro.bytes_end.value(); }
    if (ro.max_tokens.has_value()) { comma(); oss << "\"max_tokens\":" << ro.max_tokens.value(); }
    if (ro.max_bytes.has_value()) { comma(); oss << "\"max_bytes\":" << ro.max_bytes.value(); }
  }

  if (req.complete_kind.has_value()) { comma(); oss << "\"complete_kind\":\"" << JsonEscape(req.complete_kind.value()) << "\""; }

  oss << "}}";
  return oss.str();
}

static int TryServiceMode(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  if (!loc::IsServiceRunning(root)) return -1;
  std::string ep = loc::GetServiceEndpoint(root);
  auto client = loc::CreateIpcClient();
  if (!client->Connect(ep)) return -1;

  std::string json = SerializeAgentRequest(request);
  client->Send(json + "\n");

  int exit_code = 0;
  std::string line;
  while (client->ReceiveLine(line)) {
    // Detect and consume the service exit-code trailer.
    if (line.find("\"type\":\"_service_exit\"") != std::string::npos) {
      auto code_pos = line.find("\"code\":");
      if (code_pos != std::string::npos) {
        exit_code = static_cast<int>(
            std::strtol(line.c_str() + code_pos + 7, nullptr, 10));
      }
      continue;
    }
    std::cout << line << "\n";
  }
  return exit_code;
}

int RunAgentMode(int argc, char* argv[]) {
  AgentRequest request;
  if (!ParseAgentRequest(argc, argv, request)) {
    std::cout << "Invalid agent request. Use --agent:help for usage.\n";
    return 1;
  }

  int service_result = TryServiceMode(request);
  if (service_result >= 0) {
    return service_result;
  }

  return ExecuteAgentRequest(request);
}

} // namespace loc
