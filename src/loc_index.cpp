#include "loc_index.h"

#include <algorithm>
#include <cstring>

namespace loc {

SymbolIndex::SymbolIndex(ArenaAllocator& arena) : arena_(arena) {}

SymbolId SymbolIndex::AddSymbol(StringId string_id, uint32_t kind_mask) {
  SymbolId id = static_cast<SymbolId>(symbols_build_.size() + 1);
  SymbolEntry entry = {};
  entry.symbol_id = id;
  entry.string_id = string_id;
  entry.kind_mask = kind_mask;
  entry.first_posting_id = 0;
  entry.posting_count = 0;
  symbols_build_.push_back(entry);
  symbol_postings_build_.emplace_back();
  return id;
}

void SymbolIndex::AddPosting(SymbolId symbol_id, FileId file_id,
                             const std::vector<Position>& positions,
                             const std::vector<ScopeRef>& scope_refs) {
  if (symbol_id == 0 || symbol_id > symbols_build_.size()) {
    return;
  }
  BuildPosting bp;
  bp.file_id = file_id;
  bp.positions = positions;
  bp.scope_refs = scope_refs;
  symbol_postings_build_[symbol_id - 1].push_back(std::move(bp));
}

void SymbolIndex::Finalize(const StringPool& string_pool) {
  if (finalized_) {
    return;
  }

  size_t total_postings = 0;
  size_t total_positions = 0;
  size_t total_scope_refs = 0;
  for (const auto& list : symbol_postings_build_) {
    total_postings += list.size();
    for (const auto& bp : list) {
      total_positions += bp.positions.size();
      total_scope_refs += bp.scope_refs.size();
    }
  }

  symbols_ = arena_.AllocateArray<SymbolEntry>(symbols_build_.size());
  postings_ = arena_.AllocateArray<Posting>(total_postings);
  positions_ = arena_.AllocateArray<Position>(total_positions);
  scope_refs_ = arena_.AllocateArray<ScopeRef>(total_scope_refs);

  size_t posting_idx = 0;
  size_t pos_idx = 0;
  size_t scope_idx = 0;

  for (size_t i = 0; i < symbols_build_.size(); ++i) {
    SymbolEntry& entry = symbols_build_[i];
    entry.first_posting_id = static_cast<uint32_t>(posting_idx);
    entry.posting_count = static_cast<uint32_t>(symbol_postings_build_[i].size());

    for (const auto& bp : symbol_postings_build_[i]) {
      Posting p = {};
      p.posting_id = static_cast<uint32_t>(posting_idx);
      p.symbol_id = entry.symbol_id;
      p.file_id = bp.file_id;
      p.occurrence_count = static_cast<uint32_t>(bp.positions.size());
      p.positions_begin = static_cast<uint32_t>(pos_idx);
      p.positions_count = static_cast<uint32_t>(bp.positions.size());
      p.scope_refs_begin = static_cast<uint32_t>(scope_idx);
      p.scope_refs_count = static_cast<uint32_t>(bp.scope_refs.size());

      const_cast<Posting&>(postings_[posting_idx]) = p;

      for (const auto& pos : bp.positions) {
        const_cast<Position&>(positions_[pos_idx++]) = pos;
      }
      for (const auto& scope : bp.scope_refs) {
        const_cast<ScopeRef&>(scope_refs_[scope_idx++]) = scope;
      }
      ++posting_idx;
    }
  }

  if (symbols_ && !symbols_build_.empty()) {
    std::memcpy(const_cast<SymbolEntry*>(symbols_), symbols_build_.data(),
                symbols_build_.size() * sizeof(SymbolEntry));
  }

  symbol_count_ = symbols_build_.size();
  posting_count_ = total_postings;
  position_count_ = total_positions;
  scope_ref_count_ = total_scope_refs;

  RebuildHashMap();
  RebuildSortedList(string_pool);

  symbols_build_.clear();
  symbol_postings_build_.clear();

  finalized_ = true;
}

bool SymbolIndex::IsFinalized() const { return finalized_; }

SymbolId SymbolIndex::FindSymbol(StringId string_id) const {
  if (string_id == 0) {
    return 0;
  }
  // During build phase, do linear search.
  if (!finalized_) {
    for (const auto& entry : symbols_build_) {
      if (entry.string_id == string_id) {
        return entry.symbol_id;
      }
    }
    return 0;
  }
  if (hash_map_.empty()) {
    return 0;
  }
  size_t table_size = hash_map_.size();
  size_t idx =
      (static_cast<size_t>(string_id) * 0x9e3779b97f4a7c15ULL) & (table_size - 1);
  while (hash_map_[idx].key != 0) {
    if (hash_map_[idx].key == string_id) {
      return hash_map_[idx].value;
    }
    idx = (idx + 1) & (table_size - 1);
  }
  return 0;
}

bool SymbolIndex::HasSymbol(SymbolId symbol_id) const {
  return GetSymbolEntry(symbol_id) != nullptr;
}

const SymbolEntry* SymbolIndex::GetSymbolEntry(SymbolId symbol_id) const {
  if (symbol_id == 0 || symbol_id > symbol_count_) {
    return nullptr;
  }
  return &symbols_[symbol_id - 1];
}

SymbolIndex::Iterator SymbolIndex::begin() const {
  return Iterator(this, sorted_head_);
}

SymbolIndex::Iterator SymbolIndex::end() const { return Iterator(this, 0); }

SymbolIndex::PostingRange SymbolIndex::GetPostings(SymbolId symbol_id) const {
  const SymbolEntry* entry = GetSymbolEntry(symbol_id);
  if (!entry || entry->posting_count == 0) {
    return {nullptr, 0};
  }
  return {&postings_[entry->first_posting_id], entry->posting_count};
}

SymbolIndex::PositionRange SymbolIndex::GetPositions(uint32_t begin,
                                                     uint32_t count) const {
  if (!positions_ || begin >= position_count_) {
    return {nullptr, 0};
  }
  uint32_t max_count = static_cast<uint32_t>(position_count_ - begin);
  if (count > max_count) {
    count = max_count;
  }
  return {&positions_[begin], count};
}

SymbolIndex::ScopeRefRange SymbolIndex::GetScopeRefs(uint32_t begin,
                                                     uint32_t count) const {
  if (!scope_refs_ || begin >= scope_ref_count_) {
    return {nullptr, 0};
  }
  uint32_t max_count = static_cast<uint32_t>(scope_ref_count_ - begin);
  if (count > max_count) {
    count = max_count;
  }
  return {&scope_refs_[begin], count};
}

size_t SymbolIndex::SymbolCount() const { return symbol_count_; }

const SymbolEntry* SymbolIndex::SymbolsData() const { return symbols_; }

size_t SymbolIndex::PostingCount() const { return posting_count_; }

const Posting* SymbolIndex::PostingsData() const { return postings_; }

size_t SymbolIndex::PositionCount() const { return position_count_; }

const Position* SymbolIndex::PositionsData() const { return positions_; }

size_t SymbolIndex::ScopeRefCount() const { return scope_ref_count_; }

const ScopeRef* SymbolIndex::ScopeRefsData() const { return scope_refs_; }

bool SymbolIndex::RebuildFromSerialized(const SymbolEntry* symbols,
                                        size_t symbol_count,
                                        const Posting* postings,
                                        size_t posting_count,
                                        const Position* positions,
                                        size_t position_count,
                                        const ScopeRef* scope_refs,
                                        size_t scope_ref_count,
                                        const StringPool& string_pool) {
  if ((symbol_count > 0 && !symbols) || (posting_count > 0 && !postings) ||
      (position_count > 0 && !positions) ||
      (scope_ref_count > 0 && !scope_refs)) {
    return false;
  }

  symbols_build_.clear();
  symbol_postings_build_.clear();

  symbols_ = arena_.AllocateArray<SymbolEntry>(symbol_count);
  postings_ = arena_.AllocateArray<Posting>(posting_count);
  positions_ = arena_.AllocateArray<Position>(position_count);
  scope_refs_ = arena_.AllocateArray<ScopeRef>(scope_ref_count);

  if (symbol_count > 0) {
    std::memcpy(const_cast<SymbolEntry*>(symbols_), symbols,
                symbol_count * sizeof(SymbolEntry));
  }
  if (posting_count > 0) {
    std::memcpy(const_cast<Posting*>(postings_), postings,
                posting_count * sizeof(Posting));
  }
  if (position_count > 0) {
    std::memcpy(const_cast<Position*>(positions_), positions,
                position_count * sizeof(Position));
  }
  if (scope_ref_count > 0) {
    std::memcpy(const_cast<ScopeRef*>(scope_refs_), scope_refs,
                scope_ref_count * sizeof(ScopeRef));
  }

  symbol_count_ = symbol_count;
  posting_count_ = posting_count;
  position_count_ = position_count;
  scope_ref_count_ = scope_ref_count;

  RebuildHashMap();
  RebuildSortedList(string_pool);

  finalized_ = true;
  return true;
}

void SymbolIndex::RebuildHashMap() {
  size_t count = symbol_count_;
  size_t table_size = 16;
  while (table_size < count * 4 / 3) {
    table_size *= 2;
  }
  hash_map_.assign(table_size, {0, 0});
  if (count == 0) {
    return;
  }

  for (size_t i = 0; i < count; ++i) {
    SymbolId sym_id = symbols_[i].symbol_id;
    StringId str_id = symbols_[i].string_id;
    size_t idx =
        (static_cast<size_t>(str_id) * 0x9e3779b97f4a7c15ULL) & (table_size - 1);
    while (hash_map_[idx].key != 0) {
      idx = (idx + 1) & (table_size - 1);
    }
    hash_map_[idx].key = str_id;
    hash_map_[idx].value = sym_id;
  }
}

void SymbolIndex::RebuildSortedList(const StringPool& string_pool) {
  sorted_prev_.assign(symbol_count_ + 1, 0);
  sorted_next_.assign(symbol_count_ + 1, 0);

  if (symbol_count_ == 0) {
    sorted_head_ = 0;
    sorted_tail_ = 0;
    return;
  }

  std::vector<SymbolId> order;
  order.reserve(symbol_count_);
  for (size_t i = 0; i < symbol_count_; ++i) {
    order.push_back(symbols_[i].symbol_id);
  }

  std::sort(order.begin(), order.end(), [&](SymbolId a, SymbolId b) {
    const SymbolEntry* ea = GetSymbolEntry(a);
    const SymbolEntry* eb = GetSymbolEntry(b);
    std::string_view sa = string_pool.Resolve(ea->string_id);
    std::string_view sb = string_pool.Resolve(eb->string_id);
    int cmp = sa.compare(sb);
    if (cmp != 0) {
      return cmp < 0;
    }
    return a < b;
  });

  sorted_head_ = order[0];
  sorted_tail_ = order.back();

  for (size_t i = 0; i < order.size(); ++i) {
    SymbolId curr = order[i];
    sorted_prev_[curr] = (i > 0) ? order[i - 1] : 0;
    sorted_next_[curr] = (i + 1 < order.size()) ? order[i + 1] : 0;
  }
}

// -----------------------------------------------------------------------------
// Iterator
// -----------------------------------------------------------------------------

SymbolIndex::Iterator::Iterator(const SymbolIndex* index, SymbolId current)
    : index_(index), current_(current) {}

bool SymbolIndex::Iterator::operator!=(const Iterator& other) const {
  return current_ != other.current_;
}

SymbolIndex::Iterator& SymbolIndex::Iterator::operator++() {
  if (index_ && current_ != 0 && current_ < index_->sorted_next_.size()) {
    current_ = index_->sorted_next_[current_];
  } else {
    current_ = 0;
  }
  return *this;
}

SymbolId SymbolIndex::Iterator::operator*() const { return current_; }

}  // namespace loc
