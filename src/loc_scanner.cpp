#include "loc_scanner.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <unordered_set>

#ifdef _WIN32
#include <sys/stat.h>
#else
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;

namespace loc {

namespace {

constexpr uint32_t kKindFunction = 1;  // bit 0
constexpr uint32_t kKindVariable = 2;  // bit 1
constexpr uint32_t kKindClass = 4;     // bit 2
constexpr uint32_t kKindOther = 8;     // bit 3

void AddSymbol(ScannedFile& file, const std::string& text, uint32_t kind_mask,
               uint32_t line, uint32_t column, uint64_t byte_offset) {
  if (text.empty()) return;
  ScannedSymbol sym;
  sym.text = text;
  if (sym.text.size() > 256) sym.text.resize(256);
  sym.kind_mask = kind_mask;
  sym.line = line;
  sym.column = column;
  sym.byte_offset = byte_offset;
  file.symbols.push_back(std::move(sym));
}

bool IsControlKeyword(const std::string& name) {
  static const std::unordered_set<std::string> kKeywords = {
      "if",          "while",        "for",          "switch",
      "case",        "catch",        "return",       "sizeof",
      "typeof",      "alignof",      "offsetof",     "static_assert",
      "assert",      "decltype",     "try",          "else",
      "do",          "goto",         "break",        "continue",
      "throw",       "new",          "delete"};
  return kKeywords.count(name) > 0;
}

bool IsGenericKeyword(const std::string& name) {
  static const std::unordered_set<std::string> kKeywords = {
      "if",          "while",        "for",          "switch",
      "case",        "catch",        "return",       "sizeof",
      "typeof",      "alignof",      "offsetof",     "static_assert",
      "assert",      "decltype",     "try",          "else",
      "do",          "goto",         "break",        "continue",
      "throw",       "new",          "delete",       "import",
      "from",        "export",       "default",      "public",
      "private",     "protected"};
  return kKeywords.count(name) > 0;
}

void ExtractSymbolsFromLine(const std::string& line, uint32_t line_number,
                            uint64_t line_offset, uint32_t language_id,
                            ScannedFile& out_file) {
  std::smatch match;

  switch (language_id) {
    case 1:  // C/C++
    case 6:  // Java/Kotlin
    case 7:  // C#
    {
      static const std::regex kFunctionRegex(
          R"(^(?:[\t ]*(?:[\w:]+[\t ]+)*)(\w+)[\t ]*\()");
      static const std::regex kClassRegex(
          R"(^[\t ]*(?:class|struct|enum|union|namespace|interface)[\t ]+(\w+))");
      static const std::regex kVarRegex(
          R"(^[\t ]*(?:const[\t ]+)?(?:[\w:\*&<>\t ]+)[\t ]+(\w+)[\t ]*[=;])");

      if (std::regex_search(line, match, kClassRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      if (std::regex_search(line, match, kFunctionRegex)) {
        std::string name = match[1].str();
        if (!IsControlKeyword(name)) {
          AddSymbol(out_file, name, kKindFunction, line_number,
                    static_cast<uint32_t>(match.position(1) + 1),
                    line_offset + static_cast<uint64_t>(match.position(1)));
        }
      }
      if (std::regex_search(line, match, kVarRegex)) {
        AddSymbol(out_file, match[1].str(), kKindVariable, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      break;
    }

    case 2:  // Python
    {
      static const std::regex kFunctionRegex(
          R"(^[\t ]*def[\t ]+(\w+)[\t ]*\()");
      static const std::regex kClassRegex(
          R"(^[\t ]*class[\t ]+(\w+))");

      if (std::regex_search(line, match, kClassRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      if (std::regex_search(line, match, kFunctionRegex)) {
        AddSymbol(out_file, match[1].str(), kKindFunction, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      break;
    }

    case 3:  // JavaScript/TypeScript
    {
      static const std::regex kFunctionRegex(
          R"(^[\t ]*(?:function[\t ]+(\w+)|(?:const|let|var)[\t ]+(\w+)[\t ]*=[\t ]*(?:function|\(|\w+[\t ]*=>)|(\w+)[\t ]*\([^)]*\)[\t ]*\{))");
      static const std::regex kClassRegex(
          R"(^[\t ]*class[\t ]+(\w+))");

      if (std::regex_search(line, match, kClassRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      if (std::regex_search(line, match, kFunctionRegex)) {
        std::string name;
        size_t pos = 0;
        if (match[1].matched) {
          name = match[1].str();
          pos = match.position(1);
        } else if (match[2].matched) {
          name = match[2].str();
          pos = match.position(2);
        } else if (match[3].matched) {
          name = match[3].str();
          pos = match.position(3);
        }
        if (!name.empty() && !IsControlKeyword(name)) {
          AddSymbol(out_file, name, kKindFunction, line_number,
                    static_cast<uint32_t>(pos + 1),
                    line_offset + static_cast<uint64_t>(pos));
        }
      }
      break;
    }

    case 4:  // Go
    {
      static const std::regex kFunctionRegex(
          R"(^[\t ]*func[\t ]+(?:\([^)]+\)[\t ]+)?(\w+)[\t ]*\()");
      static const std::regex kTypeRegex(
          R"(^[\t ]*type[\t ]+(\w+))");

      if (std::regex_search(line, match, kTypeRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      if (std::regex_search(line, match, kFunctionRegex)) {
        AddSymbol(out_file, match[1].str(), kKindFunction, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      break;
    }

    case 5:  // Rust
    {
      static const std::regex kFunctionRegex(
          R"(^[\t ]*fn[\t ]+(\w+)[\t ]*\()");
      static const std::regex kTypeRegex(
          R"(^[\t ]*(?:struct|enum|trait|impl)[\t ]+(?:<[^>]+>[\t ]+)?(\w+))");

      if (std::regex_search(line, match, kTypeRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      if (std::regex_search(line, match, kFunctionRegex)) {
        AddSymbol(out_file, match[1].str(), kKindFunction, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      }
      break;
    }

    case 8:   // Ruby
    case 9:   // Shell
    {
      static const std::regex kFunctionRegex(
          R"(^[\t ]*(?:function[\t ]+(\w+)|def[\t ]+(\w+)|sub[\t ]+(\w+)))");

      if (std::regex_search(line, match, kFunctionRegex)) {
        std::string name;
        size_t pos = 0;
        if (match[1].matched) {
          name = match[1].str();
          pos = match.position(1);
        } else if (match[2].matched) {
          name = match[2].str();
          pos = match.position(2);
        } else if (match[3].matched) {
          name = match[3].str();
          pos = match.position(3);
        }
        if (!name.empty()) {
          AddSymbol(out_file, name, kKindFunction, line_number,
                    static_cast<uint32_t>(pos + 1),
                    line_offset + static_cast<uint64_t>(pos));
        }
      }
      break;
    }

    case 10:  // Other / generic
    default:
    {
      static const std::regex kDefRegex(
          R"(^[\t ]*(?:class|struct|enum|interface|trait|type|namespace|module)[\t ]+(\w+))");
      static const std::regex kFuncRegex(
          R"(^[\t ]*(?:def|fn|func|function)[\t ]+(\w+))");
      static const std::regex kGenericRegex(
          R"(^[\t ]*(\w+)[\t ]*(?:=|:)[\t ]*(?:function|\(|{))");

      if (std::regex_search(line, match, kDefRegex)) {
        AddSymbol(out_file, match[1].str(), kKindClass, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      } else if (std::regex_search(line, match, kFuncRegex)) {
        AddSymbol(out_file, match[1].str(), kKindFunction, line_number,
                  static_cast<uint32_t>(match.position(1) + 1),
                  line_offset + static_cast<uint64_t>(match.position(1)));
      } else if (std::regex_search(line, match, kGenericRegex)) {
        std::string name = match[1].str();
        if (!IsGenericKeyword(name)) {
          AddSymbol(out_file, name, kKindOther, line_number,
                    static_cast<uint32_t>(match.position(1) + 1),
                    line_offset + static_cast<uint64_t>(match.position(1)));
        }
      }
      break;
    }
  }
}

}  // namespace

// -------------------------------------------------------------------
// Scanner
// -------------------------------------------------------------------

Scanner::Scanner(const Options& options) : options_(options) {}

bool Scanner::Scan(std::vector<ScannedFile>& out_files,
                   std::vector<std::string>& out_errors) {
  out_files.clear();
  out_errors.clear();

  fs::path root(options_.root_path);
  if (!fs::exists(root) || !fs::is_directory(root)) {
    out_errors.push_back("Root path does not exist or is not a directory: " +
                         options_.root_path);
    return false;
  }

  try {
    for (auto it = fs::recursive_directory_iterator(
             root, fs::directory_options::skip_permission_denied);
         it != fs::recursive_directory_iterator(); ++it) {
      const auto& entry = *it;

      try {
        if (entry.is_directory()) {
          std::string dir_name = entry.path().filename().string();
          if (ShouldSkipDirectory(dir_name)) {
            it.disable_recursion_pending();
          }
          continue;
        }

        if (!entry.is_regular_file()) continue;

        std::string filename = entry.path().filename().string();
        if (!filename.empty() && filename[0] == '.') continue;

        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);

        std::error_code ec;
        uint64_t size = static_cast<uint64_t>(entry.file_size(ec));
        if (ec) continue;

        if (ShouldSkipFile(ext, size)) continue;

        fs::path abs_path = entry.path();
        fs::path rel_path = fs::relative(abs_path, root, ec);
        if (ec) {
          out_errors.push_back("Failed to get relative path for: " +
                               abs_path.string());
          continue;
        }
        std::string rel_path_str = rel_path.generic_string();

        ScannedFile file;
        if (!ScanSingleFile(abs_path.string(), rel_path_str, file)) {
          out_errors.push_back("Failed to scan file: " + rel_path_str);
          continue;
        }

        out_files.push_back(std::move(file));
      } catch (const std::exception& e) {
        out_errors.push_back(std::string("Exception while processing ") +
                             entry.path().string() + ": " + e.what());
      }
    }
  } catch (const std::exception& e) {
    out_errors.push_back(std::string("Exception during scan: ") + e.what());
    return false;
  }

  return true;
}

bool Scanner::ScanSingleFile(const std::string& absolute_path,
                             const std::string& relative_path,
                             ScannedFile& out_file) {
  out_file = ScannedFile();
  out_file.relative_path = relative_path;

  // Get file metadata
  struct __stat64 st;
  if (_wstat64(fs::path(absolute_path).wstring().c_str(), &st) != 0) {
    return false;
  }
  out_file.size_bytes = static_cast<uint64_t>(st.st_size);
  out_file.mtime_ns = static_cast<uint64_t>(st.st_mtime) * 1000000000ULL;

  // Detect language
  std::string ext = fs::path(absolute_path).extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
  out_file.language_id = DetectLanguageId(ext);
  if (out_file.language_id == 0) {
    out_file.file_status = FileStatus::kSkipped;
    return true;
  }

  if (out_file.size_bytes > options_.max_file_size) {
    out_file.file_status = FileStatus::kOversize;
    return true;
  }

  // Read content
  std::ifstream file(absolute_path, std::ios::binary);
  if (!file) {
    return false;
  }
  std::string content;
  content.resize(static_cast<size_t>(out_file.size_bytes));
  file.read(content.data(), static_cast<std::streamsize>(out_file.size_bytes));
  if (!file && !file.eof()) {
    return false;
  }
  content.resize(static_cast<size_t>(file.gcount()));

  if (IsBinaryFile(content)) {
    out_file.file_status = FileStatus::kBinary;
    return true;
  }

  out_file.content_hash64 = ComputeContentHash(content);

  // Build line starts
  out_file.line_starts.push_back(0);
  for (size_t i = 0; i < content.size(); ++i) {
    if (content[i] == '\n') {
      out_file.line_starts.push_back(static_cast<uint64_t>(i + 1));
    } else if (content[i] == '\r') {
      if (i + 1 < content.size() && content[i + 1] == '\n') {
        out_file.line_starts.push_back(static_cast<uint64_t>(i + 2));
        ++i;  // skip \n
      } else {
        out_file.line_starts.push_back(static_cast<uint64_t>(i + 1));
      }
    }
  }

  // Extract symbols
  try {
    ExtractSymbolsHeuristic(content, out_file.language_id, out_file);
  } catch (const std::regex_error&) {
    out_file.file_status = FileStatus::kParseFailed;
    return true;
  }

  out_file.extraction_mode = ExtractionMode::kHeuristic;
  out_file.file_status = FileStatus::kIndexed;
  return true;
}

bool Scanner::ShouldSkipDirectory(const std::string& dir_name) const {
  if (!dir_name.empty() && dir_name[0] == '.') return true;

  static const std::unordered_set<std::string> kSkipDirs = {
      "node_modules", "build",      "out",         "dist",
      "target",       "vendor",     "__pycache__", ".vs",
      ".idea",        ".github",    ".vscode",     "bin",
      "obj",          "Debug",      "Release",     "x64",
      "x86",          "CMakeFiles", ".gitignore",  ".gitattributes"};
  return kSkipDirs.count(dir_name) > 0;
}

bool Scanner::ShouldSkipFile(const std::string& ext, uint64_t size) const {
  if (size > options_.max_file_size) return true;
  return DetectLanguageId(ext) == 0;
}

uint32_t Scanner::DetectLanguageId(const std::string& ext) const {
  if (ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c" ||
      ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx") {
    return 1;
  }
  if (ext == ".py" || ext == ".pyw") return 2;
  if (ext == ".js" || ext == ".jsx" || ext == ".ts" || ext == ".tsx" ||
      ext == ".mjs") {
    return 3;
  }
  if (ext == ".go") return 4;
  if (ext == ".rs") return 5;
  if (ext == ".java" || ext == ".kt") return 6;
  if (ext == ".cs") return 7;
  if (ext == ".rb") return 8;
  if (ext == ".sh" || ext == ".bash" || ext == ".zsh" || ext == ".ps1") {
    return 9;
  }
  if (ext == ".swift" || ext == ".scala" || ext == ".php" ||
      ext == ".lua" || ext == ".sql" || ext == ".pl" || ext == ".pm" ||
      ext == ".r" || ext == ".m" || ext == ".mm" || ext == ".groovy" ||
      ext == ".dart" || ext == ".elm" || ext == ".ex" || ext == ".exs" ||
      ext == ".erl" || ext == ".hs" || ext == ".lhs" || ext == ".clj" ||
      ext == ".cljs" || ext == ".fs" || ext == ".fsx" || ext == ".ml" ||
      ext == ".mli" || ext == ".pas" || ext == ".pp" || ext == ".dpr" ||
      ext == ".vb" || ext == ".vba" || ext == ".vbs" || ext == ".bas" ||
      ext == ".asm" || ext == ".s" || ext == ".S" || ext == ".f" ||
      ext == ".f90" || ext == ".f95" || ext == ".jl" || ext == ".nim" ||
      ext == ".cr" || ext == ".vala" || ext == ".vapi" || ext == ".coco" ||
      ext == ".iced" || ext == ".icedc" || ext == ".ls" ||
      ext == ".livescript" || ext == ".vue" || ext == ".svelte" ||
      ext == ".scss" || ext == ".sass" || ext == ".less" || ext == ".css" ||
      ext == ".html" || ext == ".htm" || ext == ".xml" || ext == ".svg" ||
      ext == ".xhtml" || ext == ".json" || ext == ".yaml" ||
      ext == ".yml" || ext == ".toml" || ext == ".ini" || ext == ".cfg" ||
      ext == ".conf" || ext == ".md" || ext == ".rst" || ext == ".txt") {
    return 10;
  }
  return 0;
}

bool Scanner::IsBinaryFile(const std::string& content) const {
  size_t check_len = std::min(content.size(), static_cast<size_t>(8192));
  for (size_t i = 0; i < check_len; ++i) {
    if (static_cast<unsigned char>(content[i]) == '\0') return true;
  }
  return false;
}

uint64_t Scanner::ComputeContentHash(const std::string& content) const {
  constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
  constexpr uint64_t kPrime = 1099511628211ULL;
  uint64_t hash = kOffsetBasis;
  for (unsigned char byte : content) {
    hash ^= static_cast<uint64_t>(byte);
    hash *= kPrime;
  }
  return hash;
}

void Scanner::ExtractSymbolsHeuristic(const std::string& content,
                                      uint32_t language_id,
                                      ScannedFile& out_file) {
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
        ExtractSymbolsFromLine(line, line_number,
                               static_cast<uint64_t>(pos), language_id,
                               out_file);
      } catch (const std::regex_error&) {
        // Skip line on regex error
      }
    }

    if (line_end >= content.size()) break;

    if (content[line_end] == '\r') {
      ++line_end;
      if (line_end < content.size() && content[line_end] == '\n') {
        ++line_end;
      }
    } else if (content[line_end] == '\n') {
      ++line_end;
    }
    pos = line_end;
    ++line_number;
  }
}

}  // namespace loc
