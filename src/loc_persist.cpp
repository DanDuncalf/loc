#include "loc_persist.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <ios>

namespace loc {

bool IndexSerializer::WriteIndex(const std::string& path,
                                 const SymbolIndex& index,
                                 const StringPool& pool) {
  std::ofstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }

  auto pool_form = pool.GetSerializedForm();

  IndexHeader header = {};
  header.magic = 0x49434F4C;
  header.version_major = kLocSchemaVersionMajor;
  header.version_minor = kLocSchemaVersionMinor;
  header.symbol_count = index.SymbolCount();
  header.posting_count = index.PostingCount();
  header.position_count = index.PositionCount();
  header.scope_ref_count = index.ScopeRefCount();
  header.string_entry_count = pool_form.entries_count;
  header.string_bytes_size = pool_form.strings_size;

  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  if (!file) {
    return false;
  }

  uint64_t checksum = 0;
  size_t byte_idx = 0;
  auto write_data = [&](const void* data, size_t size) -> bool {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
      checksum ^= static_cast<uint64_t>(bytes[i]) << ((byte_idx % 8) * 8);
      ++byte_idx;
    }
    file.write(static_cast<const char*>(data), size);
    return file.good();
  };

  if (header.symbol_count > 0) {
    if (!write_data(index.SymbolsData(),
                    header.symbol_count * sizeof(SymbolEntry))) {
      return false;
    }
  }
  if (header.posting_count > 0) {
    if (!write_data(index.PostingsData(),
                    header.posting_count * sizeof(Posting))) {
      return false;
    }
  }
  if (header.position_count > 0) {
    if (!write_data(index.PositionsData(),
                    header.position_count * sizeof(Position))) {
      return false;
    }
  }
  if (header.scope_ref_count > 0) {
    if (!write_data(index.ScopeRefsData(),
                    header.scope_ref_count * sizeof(ScopeRef))) {
      return false;
    }
  }
  if (header.string_entry_count > 0) {
    if (!write_data(pool_form.entries,
                    header.string_entry_count * sizeof(StringPoolEntry))) {
      return false;
    }
  }
  if (header.string_bytes_size > 0) {
    if (!write_data(pool_form.strings_data, header.string_bytes_size)) {
      return false;
    }
  }

  size_t pad = (8 - (pool_form.strings_size % 8)) % 8;
  char padding[8] = {};
  if (pad > 0) {
    for (size_t i = 0; i < pad; ++i) {
      checksum ^= static_cast<uint64_t>(static_cast<uint8_t>(padding[i]))
                  << ((byte_idx % 8) * 8);
      ++byte_idx;
    }
    file.write(padding, pad);
    if (!file) {
      return false;
    }
  }

  header.checksum = checksum;

  file.seekp(0, std::ios::beg);
  file.write(reinterpret_cast<const char*>(&header), sizeof(header));
  return file.good();
}

bool IndexSerializer::ReadIndex(const std::string& path,
                                ArenaAllocator& arena, SymbolIndex& index,
                                StringPool& pool) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }

  IndexHeader header;
  file.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!file || static_cast<size_t>(file.gcount()) != sizeof(header)) {
    return false;
  }

  if (header.magic != 0x49434F4C) {
    return false;
  }
  if (header.version_major != kLocSchemaVersionMajor) {
    return false;
  }
  if (header.version_minor != kLocSchemaVersionMinor) {
    return false;
  }

  size_t symbols_size = header.symbol_count * sizeof(SymbolEntry);
  size_t postings_size = header.posting_count * sizeof(Posting);
  size_t positions_size = header.position_count * sizeof(Position);
  size_t scope_refs_size = header.scope_ref_count * sizeof(ScopeRef);
  size_t string_entries_size = header.string_entry_count * sizeof(StringPoolEntry);
  size_t strings_size = header.string_bytes_size;
  size_t strings_padding = (8 - (strings_size % 8)) % 8;

  SymbolEntry* symbols = arena.AllocateArray<SymbolEntry>(header.symbol_count);
  Posting* postings = arena.AllocateArray<Posting>(header.posting_count);
  Position* positions = arena.AllocateArray<Position>(header.position_count);
  ScopeRef* scope_refs = arena.AllocateArray<ScopeRef>(header.scope_ref_count);
  StringPoolEntry* string_entries =
      arena.AllocateArray<StringPoolEntry>(header.string_entry_count);
  char* strings =
      reinterpret_cast<char*>(arena.Allocate(strings_size + strings_padding, 1));

  if ((header.symbol_count > 0 && !symbols) ||
      (header.posting_count > 0 && !postings) ||
      (header.position_count > 0 && !positions) ||
      (header.scope_ref_count > 0 && !scope_refs) ||
      (header.string_entry_count > 0 && !string_entries) ||
      (strings_size > 0 && !strings)) {
    return false;
  }

  auto read_exact = [&](void* dest, size_t size) -> bool {
    if (size == 0) return true;
    file.read(static_cast<char*>(dest), size);
    return file && static_cast<size_t>(file.gcount()) == size;
  };

  if (!read_exact(symbols, symbols_size)) return false;
  if (!read_exact(postings, postings_size)) return false;
  if (!read_exact(positions, positions_size)) return false;
  if (!read_exact(scope_refs, scope_refs_size)) return false;
  if (!read_exact(string_entries, string_entries_size)) return false;
  if (!read_exact(strings, strings_size + strings_padding)) return false;

  uint64_t computed_checksum = 0;
  size_t byte_idx = 0;
  auto checksum_data = [&](const void* data, size_t size) {
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
      computed_checksum ^=
          static_cast<uint64_t>(bytes[i]) << ((byte_idx % 8) * 8);
      ++byte_idx;
    }
  };

  checksum_data(symbols, symbols_size);
  checksum_data(postings, postings_size);
  checksum_data(positions, positions_size);
  checksum_data(scope_refs, scope_refs_size);
  checksum_data(string_entries, string_entries_size);
  checksum_data(strings, strings_size + strings_padding);

  if (computed_checksum != header.checksum) {
    return false;
  }

  if (!pool.LoadSerializedForm(string_entries, header.string_entry_count,
                               strings, strings_size)) {
    return false;
  }

  if (!index.RebuildFromSerialized(symbols, header.symbol_count, postings,
                                   header.posting_count, positions,
                                   header.position_count, scope_refs,
                                   header.scope_ref_count, pool)) {
    return false;
  }

  return true;
}

}  // namespace loc
