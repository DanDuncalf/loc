#pragma once

#include "loc_schema.h"
#include "loc_scanner.h"
#include <string>
#include <vector>

namespace loc {

struct BuildResult {
  bool success = false;
  std::string error_message;
  ManifestSummary manifest;
};

class IndexBuilder {
 public:
  struct Options {
    std::string root_path;
    std::string loc_dir_name = ".LOC";
    size_t max_file_size = 100 * 1024 * 1024;
  };

  explicit IndexBuilder(const Options& options);

  BuildResult BuildFull();
  BuildResult BuildIncremental();

 private:
  Options options_;

  bool WriteFilesTable(const std::string& path,
                       const std::vector<ScannedFile>& files);

  bool WriteLineIndex(const std::string& path,
                      const std::vector<ScannedFile>& files);

  ManifestSummary BuildManifest(const std::vector<ScannedFile>& files,
                                const std::vector<std::string>& errors,
                                uint64_t build_time_ns,
                                uint64_t index_checksum = 0,
                                uint64_t files_checksum = 0,
                                uint64_t lineidx_checksum = 0);
};

}  // namespace loc
