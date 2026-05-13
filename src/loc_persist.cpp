#include "loc_persist.h"

#include "loc/format_constants.h"
#include "loc_platform.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <ios>
#include <limits>
#include <optional>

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
  header.magic = kIndexMagicValue;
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

LoadStatus IndexSerializer::ReadIndex(const std::string& path,
                                         ArenaAllocator& arena,
                                         SymbolIndex& index,
                                         StringPool& pool) {
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  if (!file) {
    return LoadStatus::kFileNotFound;
  }

  std::streamoff file_size_off = file.tellg();
  if (file_size_off < 0) {
    return LoadStatus::kReadError;
  }
  file.seekg(0, std::ios::beg);
  size_t file_size = static_cast<size_t>(file_size_off);

  IndexHeader header;
  file.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!file || static_cast<size_t>(file.gcount()) != sizeof(header)) {
    return LoadStatus::kReadError;
  }

  if (header.magic != kIndexMagicValue) {
    return LoadStatus::kBadMagic;
  }
  if (header.version_major != kLocSchemaVersionMajor) {
    return LoadStatus::kVersionMismatch;
  }
  if (header.version_minor != kLocSchemaVersionMinor) {
    return LoadStatus::kVersionMismatch;
  }

  // -----------------------------------------------------------------
  // Item 5: Harden binary readers with checked arithmetic.
  // -----------------------------------------------------------------
  auto checked_section_size = [&](uint64_t count,
                                  size_t elem_size) -> std::optional<size_t> {
    if (count == 0) return 0;
    if (count > std::numeric_limits<size_t>::max() / elem_size) {
      return std::nullopt;
    }
    return static_cast<size_t>(count * elem_size);
  };

  auto symbols_size_opt = checked_section_size(header.symbol_count, sizeof(SymbolEntry));
  auto postings_size_opt = checked_section_size(header.posting_count, sizeof(Posting));
  auto positions_size_opt = checked_section_size(header.position_count, sizeof(Position));
  auto scope_refs_size_opt = checked_section_size(header.scope_ref_count, sizeof(ScopeRef));
  auto string_entries_size_opt =
      checked_section_size(header.string_entry_count, sizeof(StringPoolEntry));

  if (!symbols_size_opt || !postings_size_opt || !positions_size_opt ||
      !scope_refs_size_opt || !string_entries_size_opt) {
    return LoadStatus::kOversizedCount;
  }

  size_t symbols_size = *symbols_size_opt;
  size_t postings_size = *postings_size_opt;
  size_t positions_size = *positions_size_opt;
  size_t scope_refs_size = *scope_refs_size_opt;
  size_t string_entries_size = *string_entries_size_opt;
  size_t strings_size = static_cast<size_t>(header.string_bytes_size);
  size_t strings_padding = (8 - (strings_size % 8)) % 8;

  size_t total_body_size = 0;
  if (!CheckedAddSize(total_body_size, symbols_size, total_body_size) ||
      !CheckedAddSize(total_body_size, postings_size, total_body_size) ||
      !CheckedAddSize(total_body_size, positions_size, total_body_size) ||
      !CheckedAddSize(total_body_size, scope_refs_size, total_body_size) ||
      !CheckedAddSize(total_body_size, string_entries_size, total_body_size) ||
      !CheckedAddSize(total_body_size, strings_size, total_body_size) ||
      !CheckedAddSize(total_body_size, strings_padding, total_body_size)) {
    return LoadStatus::kOversizedCount;
  }

  if (sizeof(header) + total_body_size > file_size) {
    return LoadStatus::kTruncatedData;
  }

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
    return LoadStatus::kAllocationFailure;
  }

  auto read_exact = [&](void* dest, size_t size) -> bool {
    if (size == 0) return true;
    file.read(static_cast<char*>(dest), static_cast<std::streamsize>(size));
    return file && static_cast<size_t>(file.gcount()) == size;
  };

  if (!read_exact(symbols, symbols_size)) return LoadStatus::kTruncatedData;
  if (!read_exact(postings, postings_size)) return LoadStatus::kTruncatedData;
  if (!read_exact(positions, positions_size)) return LoadStatus::kTruncatedData;
  if (!read_exact(scope_refs, scope_refs_size)) return LoadStatus::kTruncatedData;
  if (!read_exact(string_entries, string_entries_size))
    return LoadStatus::kTruncatedData;
  if (!read_exact(strings, strings_size + strings_padding))
    return LoadStatus::kTruncatedData;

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
    return LoadStatus::kChecksumMismatch;
  }

  if (!pool.LoadSerializedForm(string_entries, header.string_entry_count,
                               strings, strings_size)) {
    return LoadStatus::kRebuildFailure;
  }

  if (!index.RebuildFromSerialized(symbols, header.symbol_count, postings,
                                   header.posting_count, positions,
                                   header.position_count, scope_refs,
                                   header.scope_ref_count, pool)) {
    return LoadStatus::kRebuildFailure;
  }

  // Validate ID ranges after rebuild.
  for (size_t i = 0; i < header.posting_count; ++i) {
    if (postings[i].file_id == 0 || postings[i].symbol_id == 0) {
      return LoadStatus::kRebuildFailure;
    }
    if (postings[i].positions_count > 0) {
      size_t pos_end = postings[i].positions_begin + postings[i].positions_count;
      if (pos_end > header.position_count || pos_end < postings[i].positions_begin) {
        return LoadStatus::kRebuildFailure;
      }
    }
  }

  return LoadStatus::kOk;
}

}  // namespace loc
