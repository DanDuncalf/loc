#pragma once

#include "loc_arena.h"
#include "loc_schema.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace loc {

class SymbolIndex {
 public:
  explicit SymbolIndex(ArenaAllocator& arena);

  // Building phase: add symbols and postings. Not thread-safe.
  SymbolId AddSymbol(StringId string_id, uint32_t kind_mask = 0);
  void AddPosting(SymbolId symbol_id, FileId file_id,
                  const std::vector<Position>& positions,
                  const std::vector<ScopeRef>& scope_refs = {});

  // Finalize: build hash map and sorted linked list for queries.
  // Must be called exactly once after all symbols/postings are added.
  void Finalize(const StringPool& string_pool);
  bool IsFinalized() const;

  // Query phase
  SymbolId FindSymbol(StringId string_id) const;
  bool HasSymbol(SymbolId symbol_id) const;
  const SymbolEntry* GetSymbolEntry(SymbolId symbol_id) const;

  // Sorted iteration (lexical by resolved symbol text, then by symbol_id
  // tie-breaker)
  class Iterator {
   public:
    Iterator() = default;
    explicit Iterator(const SymbolIndex* index, SymbolId current);
    bool operator!=(const Iterator& other) const;
    Iterator& operator++();
    SymbolId operator*() const;

   private:
    const SymbolIndex* index_ = nullptr;
    SymbolId current_ = 0;
  };
  Iterator begin() const;
  Iterator end() const;

  // Access postings for a symbol
  struct PostingRange {
    const Posting* data = nullptr;
    size_t count = 0;
  };
  PostingRange GetPostings(SymbolId symbol_id) const;

  struct PositionRange {
    const Position* data = nullptr;
    size_t count = 0;
  };
  PositionRange GetPositions(uint32_t begin, uint32_t count) const;

  struct ScopeRefRange {
    const ScopeRef* data = nullptr;
    size_t count = 0;
  };
  ScopeRefRange GetScopeRefs(uint32_t begin, uint32_t count) const;

  // Accessors for serialization (valid after Finalize)
  size_t SymbolCount() const;
  const SymbolEntry* SymbolsData() const;
  size_t PostingCount() const;
  const Posting* PostingsData() const;
  size_t PositionCount() const;
  const Position* PositionsData() const;
  size_t ScopeRefCount() const;
  const ScopeRef* ScopeRefsData() const;

  // Rebuild from serialized flat arrays (used by deserializer).
  // Clears any existing data. After this, the index is finalized.
  bool RebuildFromSerialized(const SymbolEntry* symbols, size_t symbol_count,
                             const Posting* postings, size_t posting_count,
                             const Position* positions, size_t position_count,
                             const ScopeRef* scope_refs,
                             size_t scope_ref_count,
                             const StringPool& string_pool);

 private:
  ArenaAllocator& arena_;

  struct BuildPosting {
    FileId file_id = 0;
    std::vector<Position> positions;
    std::vector<ScopeRef> scope_refs;
  };

  std::vector<SymbolEntry> symbols_build_;
  std::vector<std::vector<BuildPosting>> symbol_postings_build_;

  // Finalized storage (arena-allocated flat arrays for cache efficiency)
  const SymbolEntry* symbols_ = nullptr;
  size_t symbol_count_ = 0;
  const Posting* postings_ = nullptr;
  size_t posting_count_ = 0;
  const Position* positions_ = nullptr;
  size_t position_count_ = 0;
  const ScopeRef* scope_refs_ = nullptr;
  size_t scope_ref_count_ = 0;

  // Hash map: StringId -> SymbolId (open addressing, linear probing)
  struct HashBucket {
    uint32_t key;
    uint32_t value;
  };
  std::vector<HashBucket> hash_map_;

  // Sorted linked list (prev/next indexed by symbol_id)
  std::vector<SymbolId> sorted_prev_;
  std::vector<SymbolId> sorted_next_;
  SymbolId sorted_head_ = 0;
  SymbolId sorted_tail_ = 0;

  bool finalized_ = false;

  void RebuildHashMap();
  void RebuildSortedList(const StringPool& string_pool);
};

}  // namespace loc
