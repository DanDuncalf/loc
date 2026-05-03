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

}  // namespace loc
