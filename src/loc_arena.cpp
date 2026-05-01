#include "loc_arena.h"

#include <algorithm>
#include <cstring>

namespace loc {

// -----------------------------------------------------------------------------
// ArenaAllocator
// -----------------------------------------------------------------------------

struct ArenaAllocator::Page {
  std::vector<char> buffer;
  size_t used = 0;
};

ArenaAllocator::ArenaAllocator(size_t initial_page_size) {
  size_t size = initial_page_size;
  if (size == 0) {
    size = 65536;
  }
  size = NextPowerOfTwo(size);
  current_page_size_ = size;

  Page first;
  first.buffer.resize(size);
  pages_.push_back(std::move(first));
  total_reserved_ = size;
}

ArenaAllocator::~ArenaAllocator() = default;

size_t ArenaAllocator::AlignUp(size_t value, size_t alignment) {
  size_t mask = alignment - 1;
  return (value + mask) & ~mask;
}

size_t ArenaAllocator::NextPowerOfTwo(size_t v) {
  if (v == 0) return 1;
  v--;
  v |= v >> 1;
  v |= v >> 2;
  v |= v >> 4;
  v |= v >> 8;
  v |= v >> 16;
  if constexpr (sizeof(size_t) == 8) {
    v |= v >> 32;
  }
  v++;
  return v;
}

void ArenaAllocator::AddPage(size_t min_size) {
  size_t new_size = current_page_size_;
  if (new_size < min_size) {
    new_size = NextPowerOfTwo(min_size);
  }

  Page page;
  page.buffer.resize(new_size);
  page.used = 0;
  pages_.push_back(std::move(page));
  total_reserved_ += new_size;
  current_page_size_ = std::min(new_size * 2, kMaxPageSize);
}

void* ArenaAllocator::Allocate(size_t bytes, size_t alignment) {
  if (bytes == 0) {
    return nullptr;
  }

  Page& page = pages_.back();
  size_t aligned_used = AlignUp(page.used, alignment);

  if (aligned_used + bytes > page.buffer.size()) {
    AddPage(bytes + alignment);
    Page& fresh = pages_.back();
    aligned_used = AlignUp(fresh.used, alignment);
    void* result = fresh.buffer.data() + aligned_used;
    fresh.used = aligned_used + bytes;
    total_allocated_ += bytes;
    return result;
  }

  void* result = page.buffer.data() + aligned_used;
  page.used = aligned_used + bytes;
  total_allocated_ += bytes;
  return result;
}

void ArenaAllocator::Reset() {
  if (pages_.empty()) {
    return;
  }

  total_reserved_ = pages_[0].buffer.size();
  total_allocated_ = 0;
  pages_.resize(1);
  pages_[0].used = 0;
  current_page_size_ = pages_[0].buffer.size();
}

size_t ArenaAllocator::TotalAllocated() const { return total_allocated_; }

size_t ArenaAllocator::TotalReserved() const { return total_reserved_; }

// -----------------------------------------------------------------------------
// StringPool
// -----------------------------------------------------------------------------

StringPool::StringPool(ArenaAllocator& arena) : arena_(arena) {}

uint64_t StringPool::HashString(std::string_view text) {
  uint64_t hash = 0xcbf29ce484222325ULL;
  for (char c : text) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 0x100000001b3ULL;
  }
  return hash;
}

void StringPool::RebuildHashTable() {
  size_t new_size = 16;
  while (new_size < entries_.size() * 4 / 3) {
    new_size *= 2;
  }
  hash_table_.assign(new_size, 0);
  for (size_t i = 0; i < entries_.size(); ++i) {
    StringId id = static_cast<StringId>(i + 1);
    uint64_t hash = entries_[i].hash64;
    size_t idx = hash & (new_size - 1);
    while (hash_table_[idx] != 0) {
      idx = (idx + 1) & (new_size - 1);
    }
    hash_table_[idx] = id;
  }
}

void StringPool::MaybeGrow() {
  if (entries_.size() * 4 / 3 < hash_table_.size()) {
    return;
  }
  RebuildHashTable();
}

StringId StringPool::Intern(std::string_view text) {
  uint64_t hash = HashString(text);

  if (!hash_table_.empty()) {
    size_t idx = hash & (hash_table_.size() - 1);
    for (;;) {
      StringId candidate = hash_table_[idx];
      if (candidate == 0) {
        break;
      }
      const StringPoolEntry& entry = entries_[candidate - 1];
      if (entry.hash64 == hash && entry.length == text.size()) {
        std::string_view existing(strings_data_ + entry.offset, entry.length);
        if (existing == text) {
          return candidate;
        }
      }
      idx = (idx + 1) & (hash_table_.size() - 1);
    }
  }

  if (strings_size_ + text.size() > strings_capacity_) {
    size_t new_capacity =
        std::max(strings_capacity_ * 2, strings_size_ + text.size());
    new_capacity = std::max(new_capacity, static_cast<size_t>(1024));
    char* new_block = static_cast<char*>(arena_.Allocate(new_capacity, 1));
    if (strings_size_ > 0) {
      std::memcpy(new_block, strings_data_, strings_size_);
    }
    strings_data_ = new_block;
    strings_capacity_ = new_capacity;
  }

  uint32_t offset = static_cast<uint32_t>(strings_size_);
  if (!text.empty()) {
    std::memcpy(strings_data_ + offset, text.data(), text.size());
  }
  strings_size_ += text.size();

  StringId id = static_cast<StringId>(entries_.size() + 1);
  entries_.push_back(
      {offset, static_cast<uint32_t>(text.size()), hash});
  MaybeGrow();
  return id;
}

std::string_view StringPool::Resolve(StringId id) const {
  if (id == 0 || id > entries_.size()) {
    return {};
  }
  const StringPoolEntry& entry = entries_[id - 1];
  return {strings_data_ + entry.offset, entry.length};
}

const StringPoolEntry* StringPool::GetEntry(StringId id) const {
  if (id == 0 || id > entries_.size()) {
    return nullptr;
  }
  return &entries_[id - 1];
}

size_t StringPool::Count() const { return entries_.size(); }

size_t StringPool::ByteSize() const { return strings_size_; }

StringPool::SerializedForm StringPool::GetSerializedForm() const {
  return {entries_.data(), entries_.size(), strings_data_, strings_size_};
}

bool StringPool::LoadSerializedForm(const StringPoolEntry* entries,
                                    size_t count, const char* strings_data,
                                    size_t strings_size) {
  if (!entries_.empty() || strings_size_ > 0) {
    return false;
  }
  if (count == 0) {
    return true;
  }
  if (!entries || !strings_data) {
    return false;
  }

  char* block = static_cast<char*>(arena_.Allocate(strings_size, 1));
  if (!block) {
    return false;
  }
  std::memcpy(block, strings_data, strings_size);
  strings_data_ = block;
  strings_size_ = strings_size;
  strings_capacity_ = strings_size;

  entries_.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    if (static_cast<size_t>(entries[i].offset) + entries[i].length >
        strings_size) {
      entries_.clear();
      strings_data_ = nullptr;
      strings_size_ = 0;
      strings_capacity_ = 0;
      return false;
    }
    entries_.push_back(entries[i]);
  }

  RebuildHashTable();
  return true;
}

}  // namespace loc
