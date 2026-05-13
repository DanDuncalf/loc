#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>

namespace loc {

// -------------------------------------------------------------------
// CRC64 (wraps ../shared/platform.c)
// -------------------------------------------------------------------
uint64_t ComputeCrc64(const void* data, size_t len);

// -------------------------------------------------------------------
// Atomic file replacement (wraps ../shared/platform.c)
// -------------------------------------------------------------------
bool AtomicReplaceFile(const std::string& temp_path,
                       const std::string& final_path);

// -------------------------------------------------------------------
// Overflow-checked arithmetic
// -------------------------------------------------------------------
bool CheckedMulSize(size_t a, size_t b, size_t& out);
bool CheckedAddSize(size_t a, size_t b, size_t& out);

// -------------------------------------------------------------------
// Cross-platform file metadata
// Returns false on failure.  out_size_bytes and out_mtime_ns are
// untouched on failure.
// -------------------------------------------------------------------
bool StatFile(const std::string& path,
              uint64_t& out_size_bytes,
              uint64_t& out_mtime_ns);

}  // namespace loc
