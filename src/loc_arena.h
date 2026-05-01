#pragma once

#include "loc_schema.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace loc {

class ArenaAllocator {
 public:
  explicit ArenaAllocator(size_t initial_page_size = 65536);
  ~ArenaAllocator();
  ArenaAllocator(const ArenaAllocator&) = delete;
  ArenaAllocator& operator=(const ArenaAllocator&) = delete;

  void* Allocate(size_t bytes, size_t alignment = alignof(std::max_align_t));

  template <typename T>
  T* AllocateArray(size_t count) {
    if (count == 0) return nullptr;
    return static_cast<T*>(Allocate(sizeof(T) * count, alignof(T)));
  }

  void Reset();
  size_t TotalAllocated() const;
  size_t TotalReserved() const;

 private:
  struct Page;
  std::vector<Page> pages_;
  size_t current_page_size_ = 0;
  size_t total_allocated_ = 0;
  size_t total_reserved_ = 0;

  static constexpr size_t kMaxPageSize = 4 * 1024 * 1024;

  static size_t AlignUp(size_t value, size_t alignment);
  static size_t NextPowerOfTwo(size_t v);
  void AddPage(size_t min_size);
};

class StringPool {
 public:
  explicit StringPool(ArenaAllocator& arena);

  StringId Intern(std::string_view text);
  std::string_view Resolve(StringId id) const;
  const StringPoolEntry* GetEntry(StringId id) const;
  size_t Count() const;
  size_t ByteSize() const;

  struct SerializedForm {
    const StringPoolEntry* entries = nullptr;
    size_t entries_count = 0;
    const char* strings_data = nullptr;
    size_t strings_size = 0;
  };
  SerializedForm GetSerializedForm() const;

  bool LoadSerializedForm(const StringPoolEntry* entries, size_t count,
                          const char* strings_data, size_t strings_size);

 private:
  ArenaAllocator& arena_;
  char* strings_data_ = nullptr;
  size_t strings_size_ = 0;
  size_t strings_capacity_ = 0;
  std::vector<StringPoolEntry> entries_;
  std::vector<uint32_t> hash_table_;

  static uint64_t HashString(std::string_view text);
  void RebuildHashTable();
  void MaybeGrow();
};

}  // namespace loc
