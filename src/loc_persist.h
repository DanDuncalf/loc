#pragma once

#include "loc_arena.h"
#include "loc_index.h"
#include "loc_schema.h"

#include <cstdint>
#include <string>

namespace loc {

enum class LoadStatus {
  kOk = 0,
  kFileNotFound,
  kReadError,
  kBadMagic,
  kVersionMismatch,
  kOversizedCount,
  kTruncatedData,
  kChecksumMismatch,
  kAllocationFailure,
  kRebuildFailure,
};

class IndexSerializer {
 public:
  struct IndexHeader {
    uint32_t magic;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t reserved;
    uint64_t symbol_count;
    uint64_t posting_count;
    uint64_t position_count;
    uint64_t scope_ref_count;
    uint64_t string_entry_count;
    uint64_t string_bytes_size;
    uint64_t checksum;
  };
  static_assert(sizeof(IndexHeader) == 72, "IndexHeader size mismatch");

  static bool WriteIndex(const std::string& path, const SymbolIndex& index,
                         const StringPool& pool);

  static LoadStatus ReadIndex(const std::string& path, ArenaAllocator& arena,
                              SymbolIndex& index, StringPool& pool);
};

}  // namespace loc
