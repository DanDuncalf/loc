#pragma once

#include "loc_schema.h"
#include <cstdint>
#include <string>
#include <vector>

namespace loc {

struct ScannedSymbol {
  std::string text;
  uint32_t kind_mask = 0;   // bit 0=function, bit 1=variable, bit 2=class, bit 3=other
  uint32_t line = 0;        // 1-based
  uint32_t column = 0;      // 1-based byte index within line
  uint64_t byte_offset = 0; // 0-based file offset
};

struct ScannedFile {
  std::string relative_path;       // relative to project root, using forward slashes
  uint64_t size_bytes = 0;
  uint64_t mtime_ns = 0;
  uint64_t content_hash64 = 0;
  uint32_t language_id = 0;        // 0=unknown, 1=cpp/c/h, 2=python, 3=javascript/typescript,
                                   // 4=go, 5=rust, 6=java, 7=csharp, 8=ruby, 9=shell, 10=other
  ExtractionMode extraction_mode = ExtractionMode::kHeuristic;
  FileStatus file_status = FileStatus::kIndexed;
  std::vector<uint64_t> line_starts; // byte offset of each line start (line 1 = offset 0)
  std::vector<ScannedSymbol> symbols;
};

class Scanner {
 public:
  struct Options {
    std::string root_path;
    size_t max_file_size = 100 * 1024 * 1024; // 100MB
  };

  explicit Scanner(const Options& options);

  // Scan the root directory. Returns true if scan completed (even if some files failed).
  // out_files contains successfully scanned files.
  // out_errors contains error messages for files that could not be scanned.
  bool Scan(std::vector<ScannedFile>& out_files, std::vector<std::string>& out_errors);

  // Scan a single file. Returns true on success.
  bool ScanSingleFile(const std::string& absolute_path,
                      const std::string& relative_path,
                      ScannedFile& out_file);

 private:
  Options options_;

  bool ShouldSkipDirectory(const std::string& dir_name) const;
  bool ShouldSkipFile(const std::string& ext, uint64_t size) const;
  uint32_t DetectLanguageId(const std::string& ext) const;
  bool IsBinaryFile(const std::string& content) const;
  uint64_t ComputeContentHash(const std::string& content) const;
  void ExtractSymbolsHeuristic(const std::string& content,
                               uint32_t language_id,
                               ScannedFile& out_file);
};

} // namespace loc
