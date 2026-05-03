#include "loc_platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#define PLATFORM_IMPL
extern "C" {
#include "../shared/platform.h"
}

#include <limits>

namespace loc {

uint64_t ComputeCrc64(const void* data, size_t len) {
  if (!data || len == 0) return 0;
  return static_cast<uint64_t>(platform_crc64(data, len));
}

bool AtomicReplaceFile(const std::string& temp_path,
                       const std::string& final_path) {
  if (temp_path.empty() || final_path.empty()) return false;
  return platform_move_file_replace(temp_path.c_str(), final_path.c_str());
}

bool CheckedMulSize(size_t a, size_t b, size_t& out) {
  if (a == 0 || b == 0) {
    out = 0;
    return true;
  }
  if (a > std::numeric_limits<size_t>::max() / b) {
    return false;
  }
  out = a * b;
  return true;
}

bool CheckedAddSize(size_t a, size_t b, size_t& out) {
  if (a > std::numeric_limits<size_t>::max() - b) {
    return false;
  }
  out = a + b;
  return true;
}

}  // namespace loc
