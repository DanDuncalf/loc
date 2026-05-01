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
                  uint32_t position_count) {
  JsonWriter w;
  w.BeginObject();
  w.WriteKeyValue("type", "end");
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
// Command implementations
// -------------------------------------------------------------------

int RunQuery(const AgentRequest& request) {
  if (request.args.empty()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_symbol_request",
                     "No symbol provided.");
    } else {
      std::cout << "error: invalid_symbol_request - No symbol provided.\n";
    }
    return 1;
  }

  std::string root = request.root.has_value() ? request.root.value()
                   : (request.args.size() > 1 ? request.args[1] : ".");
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
  if (!IndexSerializer::ReadIndex(index_path, arena, index, pool)) {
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

  std::string term = request.args[0];
  bool case_sensitive =
      request.query_options.has_value() ? request.query_options->case_sensitive
                                        : false;
  std::string kind =
      request.query_options.has_value() && request.query_options->kind.has_value()
          ? request.query_options->kind.value()
          : "auto";

  if (request.json) {
    WriteBeginJson(std::cout, "ready", root);
  }

  uint32_t total_symbols = 0;
  uint32_t total_files = 0;
  uint32_t total_positions = 0;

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
    };
    std::vector<TextMatch> matches;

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
        while (offset <= content.size()) {
          size_t line_end = offset;
          while (line_end < content.size() && content[line_end] != '\n' &&
                 content[line_end] != '\r') {
            ++line_end;
          }
          std::string line(content.data() + offset, line_end - offset);
          std::smatch m;
          if (std::regex_search(line, m, re)) {
            Position pos;
            pos.line = line_num;
            pos.character = static_cast<uint32_t>(m.position() + 1);
            pos.byte_offset = static_cast<uint64_t>(offset + m.position());
            positions.push_back(pos);
            any = true;
          }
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
      w.WriteKeyValue("symbol", term.c_str());
      w.WriteKeyValue("symbol_found", !matches.empty());
      w.BeginArray("files");
      for (const auto& tm : matches) {
        w.BeginObject();
        w.WriteKeyValue("uri", tm.uri.c_str());
        w.WriteKeyValue("occurrence_count",
                        static_cast<uint32_t>(tm.positions.size()));
        w.BeginArray("positions");
        for (const auto& pos : tm.positions) {
          w.BeginObject();
          w.WriteKeyValue("line", pos.line);
          w.WriteKeyValue("character", pos.character);
          w.WriteKeyValue("byte_offset", pos.byte_offset);
          w.EndObject();
        }
        w.EndArray();
        w.EndObject();
        ++total_files;
        total_positions += static_cast<uint32_t>(tm.positions.size());
      }
      w.EndArray();
      w.EndObject();
      std::cout << w.Str() << "\n";
    } else {
      for (const auto& tm : matches) {
        for (const auto& pos : tm.positions) {
          std::cout << tm.uri << ":" << pos.line << ":" << term << "\n";
        }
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
    if (sym != 0) {
      auto pr = index.GetPostings(sym);
      if (request.json) {
        JsonWriter w;
        w.BeginObject();
        w.WriteKeyValue("type", "result");
        w.WriteKeyValue("symbol", term.c_str());
        w.WriteKeyValue("symbol_found", true);
        w.BeginArray("files");
        for (size_t i = 0; i < pr.count; ++i) {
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
          w.BeginObject();
          w.WriteKeyValue("uri", uri.c_str());
          w.WriteKeyValue("occurrence_count", p.occurrence_count);
          w.BeginArray("positions");
          for (size_t j = 0; j < pos_range.count; ++j) {
            w.BeginObject();
            w.WriteKeyValue("line", pos_range.data[j].line);
            w.WriteKeyValue("character", pos_range.data[j].character);
            w.WriteKeyValue("byte_offset", pos_range.data[j].byte_offset);
            w.EndObject();
          }
          w.EndArray();
          w.EndObject();
          ++total_files;
          total_positions += p.occurrence_count;
        }
        w.EndArray();
        w.EndObject();
        std::cout << w.Str() << "\n";
      } else {
        for (size_t i = 0; i < pr.count; ++i) {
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
          for (size_t j = 0; j < pos_range.count; ++j) {
            std::cout << uri << ":" << pos_range.data[j].line << ":" << term
                      << "\n";
          }
        }
      }
    } else {
      if (request.json) {
        JsonWriter w;
        w.BeginObject();
        w.WriteKeyValue("type", "result");
        w.WriteKeyValue("symbol", term.c_str());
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
    WriteEndJson(std::cout, total_symbols, total_files, total_positions);
  }
  return 0;
}

int RunLs(const AgentRequest& request) {
  std::string path;
  if (request.root.has_value()) {
    path = request.args.empty() ? request.root.value()
                                : (fs::path(request.root.value()) / request.args[0]).string();
  } else {
    path = request.args.empty() ? "." : request.args[0];
  }
  try {
    path = fs::absolute(path).string();
  } catch (...) {
    // keep as-is
  }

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
        if (dirs_only && !entry.is_directory()) continue;
        if (files_only && !entry.is_regular_file()) continue;
        if (!GlobMatch(pattern, entry.path().filename().string())) continue;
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
        if (depth >= max_depth && it->is_directory()) {
          it.disable_recursion_pending();
        }
        if (dirs_only && !it->is_directory()) continue;
        if (files_only && !it->is_regular_file()) continue;
        if (!GlobMatch(pattern, it->path().filename().string())) continue;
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
  if (request.args.empty()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found or unreadable.");
    } else {
      std::cout << "error: invalid_read_request - File not found or unreadable.\n";
    }
    return 1;
  }

  std::string path = request.root.has_value()
                       ? (fs::path(request.root.value()) / request.args[0]).string()
                       : request.args[0];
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

  std::string output;
  bool truncated = false;
  bool used_lines = false;
  uint32_t lines_start = 1;
  uint32_t lines_end = 0;

  if (request.read_options.has_value()) {
    const auto& ro = request.read_options.value();
    if (ro.lines_start.has_value() || ro.lines_end.has_value()) {
      used_lines = true;
      if (ro.lines_start.has_value()) lines_start = ro.lines_start.value();
      if (ro.lines_end.has_value()) lines_end = ro.lines_end.value();
    } else if (ro.bytes_start.has_value() || ro.bytes_end.has_value()) {
      uint64_t start = ro.bytes_start.value_or(0);
      uint64_t end = ro.bytes_end.value_or(content.size());
      if (start > content.size()) start = content.size();
      if (end > content.size()) end = content.size();
      if (end < start) end = start;
      output = content.substr(static_cast<size_t>(start),
                              static_cast<size_t>(end - start));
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

  uint64_t hash = ComputeFnv1aHash(output);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "read");
    w.WriteKeyValue("uri", path.c_str());
    WriteEscapedKeyValue(w, "content", output);
    w.WriteKeyValue("hash", hash);
    w.WriteKeyValue("truncated", truncated);
    w.EndObject();
    std::cout << w.Str() << "\n";
  } else {
    std::cout << output;
  }
  return 0;
}

int RunOutline(const AgentRequest& request) {
  if (request.args.empty()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found or unreadable.");
    } else {
      std::cout << "error: invalid_read_request - File not found or unreadable.\n";
    }
    return 1;
  }

  std::string path = request.args[0];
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
  if (request.args.empty()) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "Scope ID required.");
    } else {
      std::cout << "error: invalid_read_request - Scope ID required.\n";
    }
    return 1;
  }

  std::string scope_id = request.args[0];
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

  std::string content;
  if (!ReadFileToString(file_path, content)) {
    if (request.json) {
      WriteErrorJson(std::cout, "invalid_read_request",
                     "File not found or unreadable.");
    } else {
      std::cout << "error: invalid_read_request - File not found or unreadable.\n";
    }
    return 1;
  }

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

  uint64_t hash = ComputeFnv1aHash(output);

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "scope");
    w.WriteKeyValue("scope_id", scope_id.c_str());
    w.WriteKeyValue("uri", file_path.c_str());
    WriteEscapedKeyValue(w, "content", output);
    w.WriteKeyValue("hash", hash);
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
  std::string path = request.root.has_value() ? request.root.value()
                   : (request.args.empty() ? "." : request.args[0]);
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

  if (request.json) {
    JsonWriter w;
    w.BeginObject();
    w.WriteKeyValue("type", "check");
    w.WriteKeyValue("has_loc", has_loc);
    w.WriteKeyValue("has_manifest", has_manifest);
    w.WriteKeyValue("index_state", parsed ? pm.index_state.c_str() : "unknown");
    w.WriteKeyValue("watcher_health_state",
                    parsed ? pm.watcher_health_state.c_str() : "unknown");
    w.WriteKeyValue("source_file_count", pm.source_file_count);
    w.WriteKeyValue("skipped_file_count", pm.skipped_file_count);
    w.WriteKeyValue("dirty_path_count_estimate", pm.dirty_path_count_estimate);
    w.WriteKeyValue("index_generation",
                    static_cast<uint64_t>(pm.index_generation));
    w.WriteKeyValue("schema_version_major", pm.schema_version_major);
    w.WriteKeyValue("schema_version_minor", pm.schema_version_minor);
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
      std::cout << "  source_file_count: " << pm.source_file_count << "\n";
      std::cout << "  skipped_file_count: " << pm.skipped_file_count << "\n";
      std::cout << "  index_generation: " << pm.index_generation << "\n";
    }
  }
  return 0;
}

int RunIndex(const AgentRequest& request) {
  std::string root = request.root.has_value() ? request.root.value()
                   : (request.args.empty() ? "." : request.args[0]);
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
      "loc --agent:<command> [args...] [options...]\n"
      "\n"
      "Commands:\n"
      "  --agent:query <term> [root] [--kind symbol|text|file|auto] [--json]\n"
      "  --agent:ls [path] [--depth N] [--pattern <glob>] [--json]\n"
      "  --agent:tree [path] [--depth N] [--json]\n"
      "  --agent:outline <file> [--json]\n"
      "  --agent:read <file> [--lines A:B|--bytes A:B] [--json]\n"
      "  --agent:scope <scope-id> [--json]\n"
      "  --agent:check [path] [--index-age|--stats] [--json]\n"
      "  --agent:complete <partial> [--limit N] [--json]\n"
      "  --agent:index [root] [--full|--incremental] [--json]\n"
      "  --agent:help\n"
      "  --agent:quit\n"
      "\n"
      "Common flags:\n"
      "  --json              Output NDJSON\n"
      "  --limit N           Limit results\n"
      "  --readiness <p>     build_if_missing|wait_for_ready|repair_if_needed|"
      "require_ready\n"
      "  --verify-live <p>   none|stat|file\n";
  return 0;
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

  // Collect positional arguments (all non-flag args immediately after command)
  for (int i = cmd_idx + 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (StartsWith(arg, "--")) break;
    out.args.push_back(arg);
  }

  // Parse flags
  for (int i = cmd_idx + 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (!StartsWith(arg, "--")) continue;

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
    } else if (arg == "--files-only") {
      out.files_only = true;
    } else if (arg == "--flat") {
      out.flat = true;
    } else if (arg == "--symbols") {
      out.symbols = true;
    } else if (arg == "--signatures") {
      out.signatures = true;
    } else if (arg == "--kind" && i + 1 < argc) {
      if (!out.query_options.has_value()) out.query_options = AgentQueryOptions();
      out.query_options->kind = argv[++i];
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
      out.query_options->surrounding_code = argv[++i];
    } else if (arg == "--readiness" && i + 1 < argc) {
      out.readiness_policy = ParseReadinessPolicy(argv[++i]);
    } else if (arg == "--verify-live" && i + 1 < argc) {
      out.verification_policy = ParseVerificationPolicy(argv[++i]);
    } else {
      // Unknown flag
      return false;
    }
  }

  return true;
}

int ExecuteAgentRequest(const AgentRequest& request) {
  switch (request.command) {
    case AgentCommand::query:    return RunQuery(request);
    case AgentCommand::ls:       return RunLs(request);
    case AgentCommand::tree:     return RunStub(request, "tree");
    case AgentCommand::check:    return RunCheck(request);
    case AgentCommand::complete: return RunStub(request, "complete");
    case AgentCommand::help:     return RunHelp(request);
    case AgentCommand::quit:     return RunStub(request, "quit");
    case AgentCommand::outline:  return RunOutline(request);
    case AgentCommand::read:     return RunRead(request);
    case AgentCommand::scope:    return RunScope(request);
    case AgentCommand::index:    return RunIndex(request);
  }
  return 1;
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

  if (!req.args.empty()) {
    comma();
    oss << "\"args\":[";
    for (size_t i = 0; i < req.args.size(); ++i) {
      if (i > 0) oss << ",";
      oss << "\"" << JsonEscape(req.args[i]) << "\"";
    }
    oss << "]";
  }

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

static bool TryServiceMode(const AgentRequest& request) {
  std::string root = request.root.value_or(".");
  if (!loc::IsServiceRunning(root)) return false;
  std::string ep = loc::GetServiceEndpoint(root);
  auto client = loc::CreateIpcClient();
  if (!client->Connect(ep)) return false;

  std::string json = SerializeAgentRequest(request);
  client->Send(json + "\n");

  std::string line;
  while (client->ReceiveLine(line)) {
    std::cout << line << "\n";
  }
  return true;
}

int RunAgentMode(int argc, char* argv[]) {
  AgentRequest request;
  if (!ParseAgentRequest(argc, argv, request)) {
    std::cout << "Invalid agent request. Use --agent:help for usage.\n";
    return 1;
  }

  if (TryServiceMode(request)) {
    return 0;
  }

  return ExecuteAgentRequest(request);
}

} // namespace loc
