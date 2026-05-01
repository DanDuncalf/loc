// Phase 5 File Watcher and Service Integration Unit Tests
// Compile with:
// cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase5.exe tests\test_phase5.cpp src\loc_watcher.cpp src\loc_service_runtime.cpp src\loc_ipc.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp

#include <iostream>
#include <fstream>
#include <filesystem>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <vector>
#include <regex>
#include <algorithm>
#include <mutex>
#include <functional>
#include <cstdint>
#include <cstdlib>

#include "../src/loc_watcher.h"
#include "../src/loc_service.h"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

static std::atomic<int> g_failures{0};

void Report(bool passed, const char* name) {
    std::cout << (passed ? "PASS" : "FAIL") << ": " << name << std::endl;
    if (!passed) ++g_failures;
}

fs::path MakeTempDir(const char* prefix) {
    fs::path tmp = fs::temp_directory_path() / (std::string(prefix) + "_loc_test");
    if (fs::exists(tmp)) fs::remove_all(tmp);
    fs::create_directories(tmp);
    return tmp;
}

uint64_t ExtractManifestGeneration(const fs::path& manifest_path) {
    std::ifstream f(manifest_path);
    if (!f) return 0;
    std::string content((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::regex re("\"index_generation\"\\s*:\\s*(\\d+)");
    std::smatch m;
    if (std::regex_search(content, m, re)) {
        return std::strtoull(m[1].str().c_str(), nullptr, 10);
    }
    return 0;
}

// ------------------------------------------------------------------
// Watcher basic tests
// ------------------------------------------------------------------

void TestWatcherStartStop() {
    fs::path tmp = MakeTempDir("watcher_startstop");
    loc::FileWatcher::Options opts;
    opts.root_path = tmp.string();
    opts.settle_ms = 100;
    opts.on_changes = [](std::vector<std::string>) {};
    loc::FileWatcher watcher(opts);

    bool started = watcher.Start();
    bool running_after_start = watcher.IsRunning();
    watcher.Stop();
    bool running_after_stop = watcher.IsRunning();

    Report(started && running_after_start && !running_after_stop, "TestWatcherStartStop");
    fs::remove_all(tmp);
}

void TestWatcherNotify() {
    fs::path tmp = MakeTempDir("watcher_notify");
    std::vector<std::string> captured;
    std::mutex mtx;

    loc::FileWatcher::Options opts;
    opts.root_path = tmp.string();
    opts.settle_ms = 100;
    opts.on_changes = [&captured, &mtx](std::vector<std::string> changed) {
        std::lock_guard<std::mutex> lock(mtx);
        captured.insert(captured.end(), changed.begin(), changed.end());
    };
    loc::FileWatcher watcher(opts);

    bool started = watcher.Start();
    if (!started) {
        Report(false, "TestWatcherNotify (start)");
        fs::remove_all(tmp);
        return;
    }

    watcher.NotifyChange("a.cpp");
    watcher.NotifyChange("b.cpp");
    std::this_thread::sleep_for(300ms);
    watcher.Stop();

    std::lock_guard<std::mutex> lock(mtx);
    bool has_a = std::find(captured.begin(), captured.end(), "a.cpp") != captured.end();
    bool has_b = std::find(captured.begin(), captured.end(), "b.cpp") != captured.end();

    Report(has_a && has_b, "TestWatcherNotify");
    fs::remove_all(tmp);
}

void TestWatcherCoalesce() {
    fs::path tmp = MakeTempDir("watcher_coalesce");
    std::vector<std::string> captured;
    std::mutex mtx;

    loc::FileWatcher::Options opts;
    opts.root_path = tmp.string();
    opts.settle_ms = 100;
    opts.on_changes = [&captured, &mtx](std::vector<std::string> changed) {
        std::lock_guard<std::mutex> lock(mtx);
        captured.insert(captured.end(), changed.begin(), changed.end());
    };
    loc::FileWatcher watcher(opts);

    bool started = watcher.Start();
    if (!started) {
        Report(false, "TestWatcherCoalesce (start)");
        fs::remove_all(tmp);
        return;
    }

    watcher.NotifyChange("x.cpp");
    std::this_thread::sleep_for(50ms);
    watcher.NotifyChange("x.cpp");
    std::this_thread::sleep_for(300ms);
    watcher.Stop();

    std::lock_guard<std::mutex> lock(mtx);
    int count = static_cast<int>(std::count(captured.begin(), captured.end(), "x.cpp"));

    Report(count == 1, "TestWatcherCoalesce");
    fs::remove_all(tmp);
}

// ------------------------------------------------------------------
// Service + watcher integration tests
// ------------------------------------------------------------------

void TestServiceWithWatch() {
    fs::path tmp = MakeTempDir("service_watch");
    {
        std::ofstream f(tmp / "main.cpp");
        f << "int main() { return 0; }\n";
    }

    loc::ServiceRuntime::Options opts;
    opts.root_path = tmp.string();
    opts.init_if_missing = true;
    opts.watch = true;
    loc::ServiceRuntime* service = new loc::ServiceRuntime(opts);

    std::thread t([service]() { service->Run(); });
    std::this_thread::sleep_for(200ms);

    bool index_exists = fs::exists(tmp / ".LOC" / "index-v1.bin");
    uint64_t gen_before = 0;
    if (index_exists) {
        gen_before = ExtractManifestGeneration(tmp / ".LOC" / "manifest.json");
    }

    // Modify the source file
    {
        std::ofstream f(tmp / "main.cpp", std::ios::app);
        f << "\n";
    }

    std::this_thread::sleep_for(500ms);

    uint64_t gen_after = 0;
    if (fs::exists(tmp / ".LOC" / "manifest.json")) {
        gen_after = ExtractManifestGeneration(tmp / ".LOC" / "manifest.json");
    }

    service->Stop();
    t.join();
    delete service;

    bool rebuilt = index_exists && (gen_after != gen_before);
    Report(rebuilt, "TestServiceWithWatch");
    fs::remove_all(tmp);
}

void TestServiceWatchIgnoresLoc() {
    fs::path tmp = MakeTempDir("service_ignore_loc");
    {
        std::ofstream f(tmp / "main.cpp");
        f << "int main() { return 0; }\n";
    }
    fs::create_directories(tmp / ".LOC" / "service");
    {
        std::ofstream f(tmp / ".LOC" / "service" / "dummy.txt");
        f << "dummy\n";
    }

    loc::ServiceRuntime::Options opts;
    opts.root_path = tmp.string();
    opts.init_if_missing = true;
    opts.watch = true;
    loc::ServiceRuntime* service = new loc::ServiceRuntime(opts);

    std::thread t([service]() { service->Run(); });
    std::this_thread::sleep_for(200ms);

    uint64_t gen_before = 0;
    if (fs::exists(tmp / ".LOC" / "manifest.json")) {
        gen_before = ExtractManifestGeneration(tmp / ".LOC" / "manifest.json");
    }

    // Modify a file inside .LOC
    {
        std::ofstream f(tmp / ".LOC" / "service" / "dummy.txt", std::ios::app);
        f << "extra\n";
    }

    std::this_thread::sleep_for(500ms);

    uint64_t gen_after = 0;
    if (fs::exists(tmp / ".LOC" / "manifest.json")) {
        gen_after = ExtractManifestGeneration(tmp / ".LOC" / "manifest.json");
    }

    service->Stop();
    t.join();
    delete service;

    bool not_rebuilt = (gen_before != 0) && (gen_after == gen_before);
    Report(not_rebuilt, "TestServiceWatchIgnoresLoc");
    fs::remove_all(tmp);
}

// ------------------------------------------------------------------
// main
// ------------------------------------------------------------------

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 5 Unit Tests" << std::endl;
    std::cout << "========================================" << std::endl;

    TestWatcherStartStop();
    TestWatcherNotify();
    TestWatcherCoalesce();
    TestServiceWithWatch();
    TestServiceWatchIgnoresLoc();

    std::cout << "========================================" << std::endl;
    if (g_failures == 0) {
        std::cout << "All tests PASSED!" << std::endl;
        return 0;
    } else {
        std::cout << g_failures << " test(s) FAILED!" << std::endl;
        return 1;
    }
}
