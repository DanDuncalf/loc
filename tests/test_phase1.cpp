// Phase 1 Core Data Plane Unit Tests
// Compile with: cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase1.exe tests\test_phase1.cpp src\loc_arena.cpp src\loc_index.cpp src\loc_persist.cpp

#include <iostream>
#include <vector>
#include <string>
#include <string_view>
#include <cstdint>
#include <cstddef>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <algorithm>
#include <numeric>

#include "../src/loc_schema.h"
#include "../src/loc_arena.h"
#include "../src/loc_index.h"
#include "../src/loc_persist.h"

namespace fs = std::filesystem;

static int g_passed = 0;
static int g_failed = 0;

#define RUN_TEST(name) \
    do { \
        std::cout << "Running " #name "..." << std::endl; \
        if (name()) { \
            ++g_passed; \
            std::cout << "PASS: " #name << std::endl; \
        } else { \
            ++g_failed; \
            std::cout << "FAIL: " #name << std::endl; \
        } \
    } while (0)

// -------------------------------------------------------------------
// ArenaAllocator Tests
// -------------------------------------------------------------------

bool TestArenaBasicAllocation() {
    loc::ArenaAllocator arena(4096);

    void* p1 = arena.Allocate(100, 1);
    if (!p1) return false;

    void* p2 = arena.Allocate(64, 8);
    if (!p2) return false;
    if ((reinterpret_cast<uintptr_t>(p2) & 7) != 0) return false;

    void* p3 = arena.Allocate(32, 16);
    if (!p3) return false;
    if ((reinterpret_cast<uintptr_t>(p3) & 15) != 0) return false;

    if (arena.TotalAllocated() < 100 + 64 + 32) return false;
    if (arena.TotalReserved() < arena.TotalAllocated()) return false;

    return true;
}

bool TestArenaArrayAllocation() {
    loc::ArenaAllocator arena(4096);
    int* arr = arena.AllocateArray<int>(50);
    if (!arr) return false;

    for (int i = 0; i < 50; ++i) {
        arr[i] = i * 2;
    }
    for (int i = 0; i < 50; ++i) {
        if (arr[i] != i * 2) return false;
    }
    return true;
}

bool TestArenaReset() {
    loc::ArenaAllocator arena(4096);
    void* p1 = arena.Allocate(100, 1);
    if (!p1) return false;

    size_t allocated_before = arena.TotalAllocated();
    arena.Reset();
    size_t allocated_after = arena.TotalAllocated();

    if (allocated_after >= allocated_before) return false;

    void* p2 = arena.Allocate(200, 8);
    if (!p2) return false;
    if ((reinterpret_cast<uintptr_t>(p2) & 7) != 0) return false;

    return true;
}

bool TestArenaLargeAllocation() {
    loc::ArenaAllocator arena(4096);
    void* p = arena.Allocate(8192, 8);
    if (!p) return false;
    if ((reinterpret_cast<uintptr_t>(p) & 7) != 0) return false;

    std::memset(p, 0xAB, 8192);
    return true;
}

// -------------------------------------------------------------------
// StringPool Tests
// -------------------------------------------------------------------

bool TestPoolInternUnique() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);

    loc::StringId id1 = pool.Intern("hello");
    loc::StringId id2 = pool.Intern("world");
    loc::StringId id3 = pool.Intern("foo");

    if (id1 == id2 || id1 == id3 || id2 == id3) return false;
    if (pool.Count() != 3) return false;
    return true;
}

bool TestPoolInternDuplicate() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);

    loc::StringId id1 = pool.Intern("duplicate");
    loc::StringId id2 = pool.Intern("duplicate");

    if (id1 != id2) return false;
    if (pool.Count() != 1) return false;
    return true;
}

bool TestPoolResolve() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);

    loc::StringId id1 = pool.Intern("alpha");
    loc::StringId id2 = pool.Intern("beta");

    std::string_view s1 = pool.Resolve(id1);
    std::string_view s2 = pool.Resolve(id2);

    if (s1 != "alpha") return false;
    if (s2 != "beta") return false;
    return true;
}

bool TestPoolManyStrings() {
    loc::ArenaAllocator arena(65536);
    loc::StringPool pool(arena);

    for (int i = 0; i < 1000; ++i) {
        std::string s = "str_" + std::to_string(i);
        pool.Intern(s.c_str());
    }

    if (pool.Count() != 1000) return false;
    if (pool.ByteSize() == 0) return false;

    // Verify all can be resolved
    for (int i = 0; i < 1000; ++i) {
        std::string expected = "str_" + std::to_string(i);
        loc::StringId id = pool.Intern(expected.c_str());
        std::string_view resolved = pool.Resolve(id);
        if (resolved != expected) return false;
    }
    return true;
}

bool TestPoolSerializedForm() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);

    pool.Intern("foo");
    pool.Intern("bar");
    pool.Intern("baz");

    auto sf = pool.GetSerializedForm();
    if (!sf.entries) return false;
    if (sf.entries_count != 3) return false;
    if (!sf.strings_data) return false;
    if (sf.strings_size == 0) return false;

    // Verify each entry points into strings_data
    for (size_t i = 0; i < sf.entries_count; ++i) {
        if (sf.entries[i].offset + sf.entries[i].length > sf.strings_size) return false;
    }
    return true;
}

bool TestPoolLoadSerializedForm() {
    loc::ArenaAllocator arena1(4096);
    loc::StringPool pool1(arena1);

    pool1.Intern("alpha");
    pool1.Intern("beta");
    pool1.Intern("gamma");

    auto sf = pool1.GetSerializedForm();

    loc::ArenaAllocator arena2(4096);
    loc::StringPool pool2(arena2);
    pool2.LoadSerializedForm(sf.entries, sf.entries_count, sf.strings_data, sf.strings_size);

    if (pool2.Count() != pool1.Count()) return false;
    if (pool2.ByteSize() != pool1.ByteSize()) return false;

    // Verify each original string can be found in the loaded pool
    loc::StringId id_a = pool2.Intern("alpha");
    loc::StringId id_b = pool2.Intern("beta");
    loc::StringId id_g = pool2.Intern("gamma");

    if (pool2.Resolve(id_a) != "alpha") return false;
    if (pool2.Resolve(id_b) != "beta") return false;
    if (pool2.Resolve(id_g) != "gamma") return false;
    return true;
}

// -------------------------------------------------------------------
// SymbolIndex Tests
// -------------------------------------------------------------------

bool TestIndexAddSymbol() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    loc::StringId sid1 = pool.Intern("Add");
    loc::StringId sid2 = pool.Intern("Sub");

    loc::SymbolId sym1 = index.AddSymbol(sid1, 1);
    loc::SymbolId sym2 = index.AddSymbol(sid2, 2);

    if (sym1 == sym2) return false;

    loc::SymbolId found1 = index.FindSymbol(sid1);
    loc::SymbolId found2 = index.FindSymbol(sid2);

    if (found1 != sym1) return false;
    if (found2 != sym2) return false;
    return true;
}

bool TestIndexAddPosting() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    loc::StringId sid = pool.Intern("Func");
    loc::SymbolId sym = index.AddSymbol(sid, 1);

    std::vector<loc::Position> positions = {
        {1, 1, 0},
        {2, 5, 10}
    };
    std::vector<loc::ScopeRef> scopes;

    index.AddPosting(sym, 1, positions, scopes);
    index.Finalize(pool);

    if (index.PostingCount() != 1) return false;
    if (index.PositionCount() != 2) return false;
    return true;
}

bool TestIndexFinalize() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    loc::StringId sid = pool.Intern("X");
    index.AddSymbol(sid, 1);

    if (index.IsFinalized()) return false;
    index.Finalize(pool);
    if (!index.IsFinalized()) return false;
    return true;
}

bool TestIndexSortedOrder() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    // Add symbols in non-alphabetical order
    std::vector<std::string> names = {"zebra", "apple", "mango", "banana", "cherry"};
    for (const auto& name : names) {
        loc::StringId sid = pool.Intern(name.c_str());
        index.AddSymbol(sid, 1);
    }

    index.Finalize(pool);

    // Collect string IDs in iteration order
    std::vector<loc::StringId> iterated;
    for (auto it = index.begin(); it != index.end(); ++it) {
        const loc::SymbolEntry* entry = index.GetSymbolEntry(*it);
        if (!entry) return false;
        iterated.push_back(entry->string_id);
    }

    if (iterated.size() != 5) return false;

    // Resolve and verify alphabetical order
    std::vector<std::string> resolved;
    for (loc::StringId sid : iterated) {
        resolved.emplace_back(pool.Resolve(sid));
    }

    std::vector<std::string> expected = {"apple", "banana", "cherry", "mango", "zebra"};
    return resolved == expected;
}

bool TestIndexMultiplePostings() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    loc::StringId sid = pool.Intern("Multi");
    loc::SymbolId sym = index.AddSymbol(sid, 1);

    std::vector<loc::Position> pos1 = {{1, 1, 0}};
    std::vector<loc::Position> pos2 = {{2, 3, 5}, {4, 5, 20}};
    std::vector<loc::ScopeRef> scopes;

    index.AddPosting(sym, 1, pos1, scopes);
    index.AddPosting(sym, 2, pos2, scopes);
    index.Finalize(pool);

    auto postings = index.GetPostings(sym);
    if (postings.count != 2) return false;
    return true;
}

bool TestIndexPositionsAndScopes() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    loc::StringId sid = pool.Intern("Detailed");
    loc::SymbolId sym = index.AddSymbol(sid, 1);

    std::vector<loc::Position> positions = {
        {10, 5, 100},
        {20, 8, 200},
        {30, 12, 300}
    };
    std::vector<loc::ScopeRef> scopes = {
        {1, 10, 30, loc::ScopeKind::kFunction},
        {2, 15, 25, loc::ScopeKind::kClass}
    };

    index.AddPosting(sym, 1, positions, scopes);
    index.Finalize(pool);

    auto postings = index.GetPostings(sym);
    if (postings.count == 0) return false;

    const loc::Posting& posting = postings.data[0];
    if (posting.positions_count != 3) return false;
    if (posting.scope_refs_count != 2) return false;

    auto pos_range = index.GetPositions(posting.positions_begin, posting.positions_count);
    size_t pos_idx = 0;
    for (size_t i = 0; i < pos_range.count; ++i) {
        const auto& pos = pos_range.data[i];
        if (pos.line != positions[pos_idx].line) return false;
        if (pos.character != positions[pos_idx].character) return false;
        if (pos.byte_offset != positions[pos_idx].byte_offset) return false;
        ++pos_idx;
    }
    if (pos_idx != 3) return false;

    auto scope_range = index.GetScopeRefs(posting.scope_refs_begin, posting.scope_refs_count);
    size_t scope_idx = 0;
    for (size_t i = 0; i < scope_range.count; ++i) {
        const auto& sr = scope_range.data[i];
        if (sr.scope_id != scopes[scope_idx].scope_id) return false;
        if (sr.first_line != scopes[scope_idx].first_line) return false;
        if (sr.last_line != scopes[scope_idx].last_line) return false;
        if (sr.scope_kind != scopes[scope_idx].scope_kind) return false;
        ++scope_idx;
    }
    if (scope_idx != 2) return false;

    return true;
}

bool TestIndexEmpty() {
    loc::ArenaAllocator arena(4096);
    loc::StringPool pool(arena);
    loc::SymbolIndex index(arena);

    index.Finalize(pool);

    if (!index.IsFinalized()) return false;
    if (index.SymbolCount() != 0) return false;
    if (index.PostingCount() != 0) return false;

    size_t count = 0;
    for (auto it = index.begin(); it != index.end(); ++it) {
        (void)it;
        ++count;
    }
    if (count != 0) return false;
    return true;
}

// -------------------------------------------------------------------
// Persistence / Roundtrip Tests
// -------------------------------------------------------------------

fs::path GetTestOutputDir() {
    fs::path dir = "test_output";
    fs::create_directories(dir);
    return dir;
}

void CleanupTestOutput() {
    fs::remove_all("test_output");
}

bool TestSerializeEmpty() {
    fs::path dir = GetTestOutputDir();
    fs::path file = dir / "empty.bin";

    loc::ArenaAllocator arena1(4096);
    loc::StringPool pool1(arena1);
    loc::SymbolIndex index1(arena1);
    index1.Finalize(pool1);

    if (!loc::IndexSerializer::WriteIndex(file.string(), index1, pool1)) return false;
    if (!fs::exists(file)) return false;

    loc::ArenaAllocator arena2(4096);
    loc::StringPool pool2(arena2);
    loc::SymbolIndex index2(arena2);

    if (loc::IndexSerializer::ReadIndex(file.string(), arena2, index2, pool2) != loc::LoadStatus::kOk) return false;

    if (!index2.IsFinalized()) return false;
    if (index2.SymbolCount() != 0) return false;
    if (index2.PostingCount() != 0) return false;
    if (pool2.Count() != 0) return false;

    fs::remove_all(dir);
    return true;
}

bool TestSerializeSimple() {
    fs::path dir = GetTestOutputDir();
    fs::path file = dir / "simple.bin";

    loc::ArenaAllocator arena1(4096);
    loc::StringPool pool1(arena1);
    loc::SymbolIndex index1(arena1);

    std::vector<loc::Position> positions = {{1, 1, 0}};
    std::vector<loc::ScopeRef> scopes;

    for (int i = 0; i < 5; ++i) {
        std::string name = "sym_" + std::to_string(i);
        loc::StringId sid = pool1.Intern(name.c_str());
        loc::SymbolId sym = index1.AddSymbol(sid, static_cast<uint32_t>(i + 1));

        for (int j = 0; j < 2; ++j) {
            index1.AddPosting(sym, static_cast<loc::FileId>(j + 1), positions, scopes);
        }
    }
    index1.Finalize(pool1);

    if (!loc::IndexSerializer::WriteIndex(file.string(), index1, pool1)) return false;

    loc::ArenaAllocator arena2(4096);
    loc::StringPool pool2(arena2);
    loc::SymbolIndex index2(arena2);

    if (loc::IndexSerializer::ReadIndex(file.string(), arena2, index2, pool2) != loc::LoadStatus::kOk) return false;

    if (!index2.IsFinalized()) return false;
    if (index2.SymbolCount() != 5) return false;
    if (index2.PostingCount() != 10) return false;

    // Verify lookups
    for (int i = 0; i < 5; ++i) {
        std::string name = "sym_" + std::to_string(i);
        loc::StringId sid = pool2.Intern(name.c_str());
        loc::SymbolId sym = index2.FindSymbol(sid);
        if (sym == 0) return false;

        auto postings = index2.GetPostings(sym);
        if (postings.count != 2) return false;
    }

    fs::remove_all(dir);
    return true;
}

bool TestSerializeManySymbols() {
    fs::path dir = GetTestOutputDir();
    fs::path file = dir / "many.bin";

    loc::ArenaAllocator arena1(65536);
    loc::StringPool pool1(arena1);
    loc::SymbolIndex index1(arena1);

    for (int i = 0; i < 1000; ++i) {
        std::string name = "symbol_" + std::to_string(i);
        loc::StringId sid = pool1.Intern(name.c_str());
        index1.AddSymbol(sid, static_cast<uint32_t>(i % 8));
    }
    index1.Finalize(pool1);

    if (!loc::IndexSerializer::WriteIndex(file.string(), index1, pool1)) return false;

    loc::ArenaAllocator arena2(65536);
    loc::StringPool pool2(arena2);
    loc::SymbolIndex index2(arena2);

    if (loc::IndexSerializer::ReadIndex(file.string(), arena2, index2, pool2) != loc::LoadStatus::kOk) return false;

    if (index2.SymbolCount() != 1000) return false;

    // Verify sorted order
    std::vector<std::string> names;
    for (auto it = index2.begin(); it != index2.end(); ++it) {
        const loc::SymbolEntry* entry = index2.GetSymbolEntry(*it);
        if (!entry) return false;
        names.emplace_back(pool2.Resolve(entry->string_id));
    }
    if (names.size() != 1000) return false;
    if (!std::is_sorted(names.begin(), names.end())) return false;

    // Verify lookups
    for (int i = 0; i < 1000; ++i) {
        std::string name = "symbol_" + std::to_string(i);
        loc::StringId sid = pool2.Intern(name.c_str());
        loc::SymbolId sym = index2.FindSymbol(sid);
        if (sym == 0) return false;
    }

    fs::remove_all(dir);
    return true;
}

bool TestSerializeChecksumValid() {
    fs::path dir = GetTestOutputDir();
    fs::path file = dir / "checksum.bin";

    loc::ArenaAllocator arena1(4096);
    loc::StringPool pool1(arena1);
    loc::SymbolIndex index1(arena1);

    loc::StringId sid = pool1.Intern("Test");
    loc::SymbolId sym = index1.AddSymbol(sid, 1);
    std::vector<loc::Position> positions = {{1, 1, 0}};
    std::vector<loc::ScopeRef> scopes;
    index1.AddPosting(sym, 1, positions, scopes);
    index1.Finalize(pool1);

    if (!loc::IndexSerializer::WriteIndex(file.string(), index1, pool1)) return false;

    // Corrupt a data byte in the middle of the file
    {
        std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
        if (!f) return false;
        f.seekp(10, std::ios::beg);
        char byte;
        f.read(&byte, 1);
        byte ^= 0xFF;
        f.seekp(10, std::ios::beg);
        f.write(&byte, 1);
    }

    loc::ArenaAllocator arena2(4096);
    loc::StringPool pool2(arena2);
    loc::SymbolIndex index2(arena2);

    // Corrupted file should fail to read
    if (loc::IndexSerializer::ReadIndex(file.string(), arena2, index2, pool2) == loc::LoadStatus::kOk) return false;

    fs::remove_all(dir);
    return true;
}

bool TestSerializeBadMagic() {
    fs::path dir = GetTestOutputDir();
    fs::path file = dir / "magic.bin";

    loc::ArenaAllocator arena1(4096);
    loc::StringPool pool1(arena1);
    loc::SymbolIndex index1(arena1);
    index1.Finalize(pool1);

    if (!loc::IndexSerializer::WriteIndex(file.string(), index1, pool1)) return false;

    // Corrupt the first byte (magic)
    {
        std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
        if (!f) return false;
        char byte = 0x00;
        f.write(&byte, 1);
    }

    loc::ArenaAllocator arena2(4096);
    loc::StringPool pool2(arena2);
    loc::SymbolIndex index2(arena2);

    if (loc::IndexSerializer::ReadIndex(file.string(), arena2, index2, pool2) == loc::LoadStatus::kOk) return false;

    fs::remove_all(dir);
    return true;
}

// -------------------------------------------------------------------
// Integration Tests
// -------------------------------------------------------------------

bool TestRoundtripDeterminism() {
    fs::path dir = GetTestOutputDir();
    fs::path file1 = dir / "det1.bin";
    fs::path file2 = dir / "det2.bin";

    auto build_and_save = [&](const fs::path& path) -> bool {
        loc::ArenaAllocator arena(65536);
        loc::StringPool pool(arena);
        loc::SymbolIndex index(arena);

        std::vector<loc::Position> positions = {{1, 1, 0}};
        std::vector<loc::ScopeRef> scopes;

        for (int i = 0; i < 50; ++i) {
            std::string name = "det_sym_" + std::to_string(i);
            loc::StringId sid = pool.Intern(name.c_str());
            loc::SymbolId sym = index.AddSymbol(sid, 1);
            index.AddPosting(sym, 1, positions, scopes);
        }
        index.Finalize(pool);
        return loc::IndexSerializer::WriteIndex(path.string(), index, pool);
    };

    if (!build_and_save(file1)) return false;
    if (!build_and_save(file2)) return false;

    // Read both files and compare byte-for-byte
    std::vector<uint8_t> data1;
    std::vector<uint8_t> data2;
    {
        std::ifstream f1(file1, std::ios::binary);
        std::ifstream f2(file2, std::ios::binary);
        data1.assign(std::istreambuf_iterator<char>(f1),
                     std::istreambuf_iterator<char>());
        data2.assign(std::istreambuf_iterator<char>(f2),
                     std::istreambuf_iterator<char>());
    }

    if (data1.size() != data2.size()) return false;
    if (data1 != data2) return false;

    fs::remove_all(dir);
    return true;
}

// -------------------------------------------------------------------
// Main
// -------------------------------------------------------------------

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 1 Core Data Plane Tests" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << std::endl;

    CleanupTestOutput();

    RUN_TEST(TestArenaBasicAllocation);
    RUN_TEST(TestArenaArrayAllocation);
    RUN_TEST(TestArenaReset);
    RUN_TEST(TestArenaLargeAllocation);

    RUN_TEST(TestPoolInternUnique);
    RUN_TEST(TestPoolInternDuplicate);
    RUN_TEST(TestPoolResolve);
    RUN_TEST(TestPoolManyStrings);
    RUN_TEST(TestPoolSerializedForm);
    RUN_TEST(TestPoolLoadSerializedForm);

    RUN_TEST(TestIndexAddSymbol);
    RUN_TEST(TestIndexAddPosting);
    RUN_TEST(TestIndexFinalize);
    RUN_TEST(TestIndexSortedOrder);
    RUN_TEST(TestIndexMultiplePostings);
    RUN_TEST(TestIndexPositionsAndScopes);
    RUN_TEST(TestIndexEmpty);

    RUN_TEST(TestSerializeEmpty);
    RUN_TEST(TestSerializeSimple);
    RUN_TEST(TestSerializeManySymbols);
    RUN_TEST(TestSerializeChecksumValid);
    RUN_TEST(TestSerializeBadMagic);

    RUN_TEST(TestRoundtripDeterminism);

    std::cout << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 1 Tests: " << g_passed << " passed, " << g_failed << " failed" << std::endl;
    std::cout << "========================================" << std::endl;

    CleanupTestOutput();

    return g_failed > 0 ? 1 : 0;
}
