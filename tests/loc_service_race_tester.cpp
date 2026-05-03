// loc_service_race_tester.cpp
// Stress test for LOC service concurrency, agent mode, and IPC.
//
// Compile with:
//   cl /std:c++17 /W3 /EHsc /Fe:tests\loc_service_race_tester.exe
//      tests\loc_service_race_tester.cpp src\*.cpp
//   or g++ -std=c++17 -pthread -o tests/loc_service_race_tester
//      tests/loc_service_race_tester.cpp src/*.cpp

#include "../src/loc_agent.h"
#include "../src/loc_builder.h"
#include "../src/loc_ipc.h"
#include "../src/loc_schema.h"
#include "../src/loc_service.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <random>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

// -------------------------------------------------------------------
// Constants
// -------------------------------------------------------------------
constexpr int kDefaultDurationSeconds = 30;
constexpr int kDefaultThreads = 8;
constexpr int kMaxLatencyBuckets = 6;
constexpr uint64_t kWatchdogTimeoutMs = 5000;

// -------------------------------------------------------------------
// Parsed options
// -------------------------------------------------------------------
struct RaceOptions {
  int duration_seconds = kDefaultDurationSeconds;
  int thread_count = kDefaultThreads;
  bool no_service = false;
  bool agent_only = false;
  bool ipc_only = false;
  bool verbose = false;
};

// -------------------------------------------------------------------
// Worker stats (per worker instance)
// -------------------------------------------------------------------
struct LatencyStats {
  uint64_t min_us = 0;
  uint64_t max_us = 0;
  uint64_t p50_us = 0;
  uint64_t p95_us = 0;
};

struct WorkerSummary {
  std::string worker_type;
  uint64_t operations = 0;
  uint64_t failures = 0;
  uint64_t busy_responses = 0;
  uint64_t connect_failures = 0;
  LatencyStats latency;
};

struct RaceSummary {
  bool success = true;
  std::string service_health = "unknown";
  bool generation_monotonic = true;
  std::vector<WorkerSummary> workers;
  uint64_t total_operations = 0;
  uint64_t total_failures = 0;
  uint64_t total_busy = 0;
  uint64_t total_connect_failures = 0;
  std::string error_message;
};

// -------------------------------------------------------------------
// Shared state
// -------------------------------------------------------------------
std::atomic<bool> g_stop{false};
std::atomic<bool> g_service_crashed{false};
std::atomic<bool> g_service_hung{false};
std::atomic<uint64_t> g_last_generation{0};
std::atomic<uint64_t> g_generation_violations{0};
std::string g_project_root;
std::string g_endpoint;

// -------------------------------------------------------------------
// Helpers
// -------------------------------------------------------------------

uint64_t CurrentTimeUs() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::steady_clock::now().time_since_epoch())
          .count());
}

fs::path MakeTempProjectRoot() {
  fs::path tmp =
      fs::temp_directory_path() / "loc_race_test_project";
  if (fs::exists(tmp)) {
    fs::remove_all(tmp);
  }
  fs::create_directories(tmp / "src");
  fs::create_directories(tmp / "include");

  {
    std::ofstream f(tmp / "src" / "main.cpp");
    f << "#include \"utils.h\"\n";
    f << "int main() { helper(); return 0; }\n";
  }
  {
    std::ofstream f(tmp / "src" / "utils.cpp");
    f << "#include \"utils.h\"\n";
    f << "void helper() {}\n";
    f << "void helper2() {}\n";
    f << "class Foo { public: void bar(); };\n";
    f << "void Foo::bar() {}\n";
  }
  {
    std::ofstream f(tmp / "include" / "utils.h");
    f << "#pragma once\n";
    f << "void helper();\n";
    f << "void helper2();\n";
    f << "class Foo { public: void bar(); };\n";
  }
  return tmp;
}

bool BuildIndexForRoot(const std::string& root) {
  loc::IndexBuilder::Options opts;
  opts.root_path = root;
  loc::IndexBuilder builder(opts);
  auto result = builder.BuildFull();
  return result.success;
}

uint64_t ExtractManifestGeneration(const fs::path& manifest_path) {
  std::ifstream f(manifest_path);
  if (!f) return 0;
  std::string content((std::istreambuf_iterator<char>(f)),
                      std::istreambuf_iterator<char>());
  std::regex re("\"index_generation\"\\s*:\\s*(\\d+)");
  std::smatch m;
  if (std::regex_search(content, m, re)) {
    return std::strtoull(m[1].str().c_str(), nullptr, 10);
  }
  return 0;
}

bool CheckGenerationMonotonic(const fs::path& manifest_path) {
  uint64_t gen = ExtractManifestGeneration(manifest_path);
  if (gen == 0) return true;
  uint64_t prev = g_last_generation.load(std::memory_order_relaxed);
  while (gen < prev) {
    // Generation regressed; record violation but don't update.
    ++g_generation_violations;
    return false;
  }
  if (gen > prev) {
    g_last_generation.compare_exchange_strong(prev, gen,
                                               std::memory_order_relaxed);
  }
  return true;
}

LatencyStats ComputeLatencyStats(std::vector<uint64_t> latencies) {
  LatencyStats stats;
  if (latencies.empty()) {
    stats.min_us = 0;
    stats.max_us = 0;
    stats.p50_us = 0;
    stats.p95_us = 0;
    return stats;
  }
  std::sort(latencies.begin(), latencies.end());
  stats.min_us = latencies.front();
  stats.max_us = latencies.back();
  size_t p50_idx = (latencies.size() * 50) / 100;
  size_t p95_idx = (latencies.size() * 95) / 100;
  if (p50_idx >= latencies.size()) p50_idx = latencies.size() - 1;
  if (p95_idx >= latencies.size()) p95_idx = latencies.size() - 1;
  stats.p50_us = latencies[p50_idx];
  stats.p95_us = latencies[p95_idx];
  return stats;
}

// Escape a string for simple JSON output.
std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 2);
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[7];
          std::snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  return out;
}

// -------------------------------------------------------------------
// Worker 1: Agent CLI direct-mode worker
// -------------------------------------------------------------------
void RunAgentWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  std::vector<uint64_t> latencies;
  latencies.reserve(1024);

  std::random_device rd;
  std::mt19937 rng(rd());
  std::uniform_int_distribution<int> cmd_dist(0, 4);

  while (!g_stop.load(std::memory_order_relaxed)) {
    loc::AgentRequest req;
    req.json = true;
    req.root = g_project_root;
    req.readiness_policy = loc::ReadinessPolicy::wait_for_ready;

    int cmd = cmd_dist(rng);
    switch (cmd) {
      case 0:
        req.command = loc::AgentCommand::query;
        req.terms = {"helper"};
        break;
      case 1:
        req.command = loc::AgentCommand::read;
        req.file = "src/main.cpp";
        break;
      case 2:
        req.command = loc::AgentCommand::outline;
        req.file = "include/utils.h";
        break;
      case 3:
        req.command = loc::AgentCommand::ls;
        req.path = "include";
        break;
      case 4:
        req.command = loc::AgentCommand::check;
        break;
    }

    uint64_t t0 = CurrentTimeUs();
    int rc = loc::ExecuteAgentRequest(req);
    uint64_t t1 = CurrentTimeUs();
    uint64_t latency = (t1 > t0) ? (t1 - t0) : 0;

    ++out_stats.operations;
    latencies.push_back(latency);
    if (rc != 0) {
      ++out_stats.failures;
      if (opts.verbose) {
        std::cerr << "[agent] command failed: " << cmd << "\n";
      }
    }
  }

  out_stats.latency = ComputeLatencyStats(std::move(latencies));
}

// -------------------------------------------------------------------
// Worker 2: Direct IPC worker
// -------------------------------------------------------------------
void RunIpcWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  std::vector<uint64_t> latencies;
  latencies.reserve(1024);

  std::random_device rd;
  std::mt19937 rng(rd());
  std::uniform_int_distribution<int> cmd_dist(0, 3);

  while (!g_stop.load(std::memory_order_relaxed)) {
    auto client = loc::CreateIpcClient();
    if (!client->Connect(g_endpoint)) {
      ++out_stats.connect_failures;
      std::this_thread::sleep_for(10ms);
      continue;
    }

    int cmd = cmd_dist(rng);
    std::string request_json;
    switch (cmd) {
      case 0:
        request_json =
            "{\"version\":\"1\",\"request_id\":\"r1\","
            "\"command\":\"query\",\"payload\":{\"terms\":["
            "\"helper\"],\"root\":\"" +
            JsonEscape(g_project_root) + "\"}}";
        break;
      case 1:
        request_json =
            "{\"version\":\"1\",\"request_id\":\"r2\","
            "\"command\":\"read\",\"payload\":{\"file\":"
            "\"src/main.cpp\",\"root\":\"" +
            JsonEscape(g_project_root) + "\"}}";
        break;
      case 2:
        request_json =
            "{\"version\":\"1\",\"request_id\":\"r3\","
            "\"command\":\"check\",\"payload\":{\"root\":\"" +
            JsonEscape(g_project_root) + "\"}}";
        break;
      case 3:
        request_json =
            "{\"version\":\"1\",\"request_id\":\"r4\","
            "\"command\":\"ls\",\"payload\":{\"path\":"
            "\"src\",\"root\":\"" +
            JsonEscape(g_project_root) + "\"}}";
        break;
    }

    uint64_t t0 = CurrentTimeUs();
    if (!client->Send(request_json + "\n")) {
      ++out_stats.connect_failures;
      client->Disconnect();
      continue;
    }

    std::string response;
    bool got_response = false;
    while (client->ReceiveLine(response)) {
      got_response = true;
      if (response.find("\"type\":\"error\"") != std::string::npos) {
        ++out_stats.failures;
      }
      if (response.find("\"type\":\"begin\"") != std::string::npos) {
        // Validate basic begin structure.
        if (response.find("\"index_state\"") == std::string::npos) {
          ++out_stats.failures;
        }
      }
    }
    uint64_t t1 = CurrentTimeUs();
    client->Disconnect();

    uint64_t latency = (t1 > t0) ? (t1 - t0) : 0;
    ++out_stats.operations;
    latencies.push_back(latency);
    if (!got_response) {
      ++out_stats.failures;
    }
  }

  out_stats.latency = ComputeLatencyStats(std::move(latencies));
}

// -------------------------------------------------------------------
// Worker 3: File churn
// -------------------------------------------------------------------
void RunChurnWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  std::vector<uint64_t> latencies;
  std::random_device rd;
  std::mt19937 rng(rd());
  std::uniform_int_distribution<int> action_dist(0, 3);
  int file_counter = 0;

  while (!g_stop.load(std::memory_order_relaxed)) {
    fs::path churn_dir = fs::path(g_project_root) / "churn";
    if (!fs::exists(churn_dir)) {
      try {
        fs::create_directories(churn_dir);
      } catch (...) {
        // Ignore races.
      }
    }

    uint64_t t0 = CurrentTimeUs();
    int action = action_dist(rng);
    ++out_stats.operations;

    try {
      switch (action) {
        case 0: {  // create
          std::string name = "churn_" + std::to_string(++file_counter) + ".cpp";
          std::ofstream f(churn_dir / name);
          f << "void churn_func_" << file_counter << "() {}\n";
          break;
        }
        case 1: {  // edit
          for (const auto& entry : fs::directory_iterator(churn_dir)) {
            std::ofstream f(entry.path(), std::ios::app);
            f << "// edit " << file_counter << "\n";
            break;
          }
          break;
        }
        case 2: {  // rename
          for (const auto& entry : fs::directory_iterator(churn_dir)) {
            std::string name = entry.path().filename().string();
            if (name.find("churn_") == 0) {
              fs::path to = churn_dir / (name + ".bak");
              fs::rename(entry.path(), to);
              fs::rename(to, entry.path());
              break;
            }
          }
          break;
        }
        case 3: {  // delete
          for (const auto& entry : fs::directory_iterator(churn_dir)) {
            std::string name = entry.path().filename().string();
            if (name.find("churn_") == 0 && name.find(".bak") == std::string::npos) {
              fs::remove(entry.path());
              break;
            }
          }
          break;
        }
      }
    } catch (const std::exception& e) {
      // Filesystem races during concurrent service access are expected;
      // do not count them as test failures.
      if (opts.verbose) {
        std::cerr << "[churn] expected race: " << e.what() << "\n";
      }
    }

    uint64_t t1 = CurrentTimeUs();
    latencies.push_back((t1 > t0) ? (t1 - t0) : 0);
    std::this_thread::sleep_for(5ms);
  }

  out_stats.latency = ComputeLatencyStats(std::move(latencies));
}

// -------------------------------------------------------------------
// Worker 4: Service status / stop-resistance
// -------------------------------------------------------------------
void RunStatusWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  std::vector<uint64_t> latencies;
  while (!g_stop.load(std::memory_order_relaxed)) {
    uint64_t t0 = CurrentTimeUs();
    ++out_stats.operations;

    if (!opts.no_service) {
      bool running = loc::IsServiceRunning(g_project_root);
      if (!running) {
        ++out_stats.failures;
        if (opts.verbose) {
          std::cerr << "[status] service not running unexpectedly\n";
        }
      }

      std::string ep = loc::GetServiceEndpoint(g_project_root);
      if (ep.empty()) {
        ++out_stats.failures;
      }
    }

    fs::path manifest_path =
        fs::path(g_project_root) / ".LOC" / loc::kManifestFileName;
    if (fs::exists(manifest_path)) {
      if (!CheckGenerationMonotonic(manifest_path)) {
        ++out_stats.failures;
        if (opts.verbose) {
          std::cerr << "[status] generation regression detected\n";
        }
      }
    }

    uint64_t t1 = CurrentTimeUs();
    latencies.push_back((t1 > t0) ? (t1 - t0) : 0);
    std::this_thread::sleep_for(50ms);
  }

  out_stats.latency = ComputeLatencyStats(std::move(latencies));
}

// -------------------------------------------------------------------
// Worker 5: Watchdog
// -------------------------------------------------------------------
void RunWatchdogWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  while (!g_stop.load(std::memory_order_relaxed)) {
    ++out_stats.operations;

    if (opts.no_service) {
      std::this_thread::sleep_for(100ms);
      continue;
    }

    auto client = loc::CreateIpcClient();
    if (!client->Connect(g_endpoint)) {
      ++out_stats.connect_failures;
      std::this_thread::sleep_for(100ms);
      continue;
    }

    std::string ping =
        "{\"version\":\"1\",\"request_id\":\"ping\","
        "\"command\":\"check\",\"payload\":{}}";

    uint64_t t0 = CurrentTimeUs();
    bool sent = client->Send(ping + "\n");
    bool got_response = false;
    std::string response;
    if (sent) {
      got_response = client->ReceiveLine(response);
    }
    uint64_t t1 = CurrentTimeUs();
    client->Disconnect();

    uint64_t latency_ms = (t1 - t0) / 1000;
    if (!sent || !got_response) {
      ++out_stats.failures;
      ++out_stats.connect_failures;
    } else if (latency_ms > kWatchdogTimeoutMs) {
      g_service_hung.store(true, std::memory_order_relaxed);
      ++out_stats.failures;
      if (opts.verbose) {
        std::cerr << "[watchdog] hang detected: " << latency_ms << " ms\n";
      }
    }

    std::this_thread::sleep_for(100ms);
  }
}

// -------------------------------------------------------------------
// Worker 6: Malformed request worker
// -------------------------------------------------------------------
void RunMalformedWorker(WorkerSummary& out_stats, const RaceOptions& opts) {
  std::random_device rd;
  std::mt19937 rng(rd());
  std::uniform_int_distribution<int> case_dist(0, 4);

  while (!g_stop.load(std::memory_order_relaxed)) {
    if (opts.no_service) {
      std::this_thread::sleep_for(50ms);
      continue;
    }

    auto client = loc::CreateIpcClient();
    if (!client->Connect(g_endpoint)) {
      ++out_stats.connect_failures;
      std::this_thread::sleep_for(10ms);
      continue;
    }

    std::string request_json;
    int c = case_dist(rng);
    switch (c) {
      case 0:
        // Missing version.
        request_json =
            "{\"request_id\":\"bad1\",\"command\":\"query\"}";
        break;
      case 1:
        // Unknown command.
        request_json =
            "{\"version\":\"1\",\"request_id\":\"bad2\","
            "\"command\":\"destroy\",\"payload\":{}}";
        break;
      case 2:
        // Empty payload.
        request_json =
            "{\"version\":\"1\",\"request_id\":\"bad3\","
            "\"command\":\"query\",\"payload\":{}}";
        break;
      case 3:
        // Oversized symbols array (bounded).
        request_json =
            "{\"version\":\"1\",\"request_id\":\"bad4\","
            "\"command\":\"query\",\"payload\":{\"symbols\":["
            "\"a\",\"b\",\"c\",\"d\",\"e\",\"f\",\"g\",\"h\","
            "\"i\",\"j\",\"k\",\"l\",\"m\",\"n\",\"o\",\"p\"]}}";
        break;
      case 4:
        // Bad JSON structure.
        request_json = "{\"version\":\"1\",\"command\":\"query\"";
        break;
    }

    uint64_t t0 = CurrentTimeUs();
    client->Send(request_json + "\n");
    std::string response;
    bool got_any = false;
    while (client->ReceiveLine(response)) {
      got_any = true;
    }
    uint64_t t1 = CurrentTimeUs();
    client->Disconnect();

    ++out_stats.operations;
    if (!got_any) {
      // Service did not crash (we got EOF), but we expected some error
      // envelope for well-formed bad requests.  For truly malformed JSON
      // an EOF without crash is acceptable.
      if (c != 4) {
        ++out_stats.failures;
      }
    }
    // Crashes are detected by the main thread watching for unexpected
    // service termination.
    std::this_thread::sleep_for(5ms);
  }
}

// -------------------------------------------------------------------
// Service wrapper
// -------------------------------------------------------------------
class ServiceWrapper {
 public:
  explicit ServiceWrapper(const std::string& root) {
    loc::ServiceRuntime::Options opts;
    opts.root_path = root;
    opts.init_if_missing = true;
    opts.watch = true;
    opts.threads = 4;
    runtime_ = std::make_unique<loc::ServiceRuntime>(opts);
    thread_ = std::thread([this]() { runtime_->Run(); });

    // Wait for service to become running.
    for (int i = 0; i < 200; ++i) {
      if (runtime_->IsRunning()) break;
      std::this_thread::sleep_for(50ms);
    }
  }

  ~ServiceWrapper() {
    if (runtime_) {
      runtime_->Stop();
    }
    if (thread_.joinable()) {
      thread_.join();
    }
  }

  bool IsRunning() const {
    return runtime_ && runtime_->IsRunning();
  }

 private:
  std::unique_ptr<loc::ServiceRuntime> runtime_;
  std::thread thread_;
};

// -------------------------------------------------------------------
// CLI parsing
// -------------------------------------------------------------------
bool ParseOptions(int argc, char* argv[], RaceOptions& out) {
  for (int i = 1; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "--duration" && i + 1 < argc) {
      out.duration_seconds = std::atoi(argv[++i]);
      if (out.duration_seconds <= 0) out.duration_seconds = 1;
    } else if (arg == "--threads" && i + 1 < argc) {
      out.thread_count = std::atoi(argv[++i]);
      if (out.thread_count <= 0) out.thread_count = 1;
    } else if (arg == "--no-service") {
      out.no_service = true;
    } else if (arg == "--agent-only") {
      out.agent_only = true;
    } else if (arg == "--ipc-only") {
      out.ipc_only = true;
    } else if (arg == "--verbose") {
      out.verbose = true;
    } else if (arg == "--help" || arg == "-?") {
      return false;
    } else {
      std::cerr << "Unknown argument: " << arg << "\n";
      return false;
    }
  }
  return true;
}

void PrintUsage(const char* prog) {
  std::cout << "Usage: " << prog << " [options]\n"
            << "Options:\n"
            << "  --duration <seconds>   Duration of the race (default: 30)\n"
            << "  --threads <N>          Number of worker threads (default: 8)\n"
            << "  --no-service           Skip service tests\n"
            << "  --agent-only           Only test agent CLI mode\n"
            << "  --ipc-only             Only test direct IPC mode\n"
            << "  --verbose              Print per-failure details\n"
            << "  --help                 Show this message\n";
}

// -------------------------------------------------------------------
// JSON summary output
// -------------------------------------------------------------------
void PrintJsonSummary(const RaceSummary& summary) {
  std::cout << "{\n";
  std::cout << "  \"success\": " << (summary.success ? "true" : "false")
            << ",\n";
  std::cout << "  \"service_health\": \"" << JsonEscape(summary.service_health)
            << "\",\n";
  std::cout << "  \"generation_monotonic\": "
            << (summary.generation_monotonic ? "true" : "false") << ",\n";
  std::cout << "  \"total_operations\": " << summary.total_operations << ",\n";
  std::cout << "  \"total_failures\": " << summary.total_failures << ",\n";
  std::cout << "  \"total_busy\": " << summary.total_busy << ",\n";
  std::cout << "  \"total_connect_failures\": " << summary.total_connect_failures
            << ",\n";
  if (!summary.error_message.empty()) {
    std::cout << "  \"error_message\": \""
              << JsonEscape(summary.error_message) << "\",\n";
  }
  std::cout << "  \"workers\": [\n";
  for (size_t i = 0; i < summary.workers.size(); ++i) {
    const auto& w = summary.workers[i];
    std::cout << "    {\n";
    std::cout << "      \"worker_type\": \"" << JsonEscape(w.worker_type)
              << "\",\n";
    std::cout << "      \"operations\": " << w.operations << ",\n";
    std::cout << "      \"failures\": " << w.failures << ",\n";
    std::cout << "      \"busy_responses\": " << w.busy_responses << ",\n";
    std::cout << "      \"connect_failures\": " << w.connect_failures << ",\n";
    std::cout << "      \"latency_us\": {\n";
    std::cout << "        \"min\": " << w.latency.min_us << ",\n";
    std::cout << "        \"max\": " << w.latency.max_us << ",\n";
    std::cout << "        \"p50\": " << w.latency.p50_us << ",\n";
    std::cout << "        \"p95\": " << w.latency.p95_us << "\n";
    std::cout << "      }\n";
    std::cout << "    }";
    if (i + 1 < summary.workers.size()) std::cout << ",";
    std::cout << "\n";
  }
  std::cout << "  ]\n";
  std::cout << "}\n";
}

// -------------------------------------------------------------------
// Main
// -------------------------------------------------------------------
}  // namespace

int main(int argc, char* argv[]) {
  RaceOptions opts;
  if (!ParseOptions(argc, argv, opts)) {
    PrintUsage(argv[0]);
    return opts.no_service ? 0 : 1;
  }

  std::cout << "LOC Service Race Tester\n";
  std::cout << "Duration: " << opts.duration_seconds << " s\n";
  std::cout << "Threads:  " << opts.thread_count << "\n";

  // 1. Create temp project.
  fs::path tmp = MakeTempProjectRoot();
  g_project_root = tmp.string();
  std::cout << "Temp root: " << g_project_root << "\n";

  // 2. Build index.
  if (!BuildIndexForRoot(g_project_root)) {
    std::cerr << "Failed to build initial index.\n";
    fs::remove_all(tmp);
    return 1;
  }
  std::cout << "Index built.\n";

  // 3. Start service (unless --no-service).
  std::unique_ptr<ServiceWrapper> service_wrapper;
  if (!opts.no_service) {
    {
      std::ofstream dbg("tests\\race_debug.txt", std::ios::app);
      dbg << "creating ServiceWrapper\n" << std::flush;
    }
    service_wrapper = std::make_unique<ServiceWrapper>(g_project_root);
    {
      std::ofstream dbg("tests\\race_debug.txt", std::ios::app);
      dbg << "ServiceWrapper created, running=" << service_wrapper->IsRunning() << "\n" << std::flush;
    }
    if (!service_wrapper->IsRunning()) {
      std::cerr << "Service failed to start.\n";
      fs::remove_all(tmp);
      return 1;
    }
    g_endpoint = loc::GetServiceEndpoint(g_project_root);
    std::cout << "Service running. Endpoint: " << g_endpoint << "\n";
  }

  // Seed generation from manifest.
  fs::path manifest_path = tmp / ".LOC" / loc::kManifestFileName;
  g_last_generation.store(ExtractManifestGeneration(manifest_path),
                          std::memory_order_relaxed);

  // 4. Launch workers.
  std::vector<WorkerSummary> worker_stats(opts.thread_count);
  std::vector<std::thread> threads;
  threads.reserve(opts.thread_count);

  for (int i = 0; i < opts.thread_count; ++i) {
    int worker_type = i % 6;  // 6 worker types
    threads.emplace_back([i, worker_type, &opts, &worker_stats]() {
      WorkerSummary& stats = worker_stats[i];
      switch (worker_type) {
        case 0:
          if (!opts.ipc_only) {
            stats.worker_type = "agent_cli";
            RunAgentWorker(stats, opts);
          } else {
            stats.worker_type = "idle";
            while (!g_stop.load(std::memory_order_relaxed)) {
              std::this_thread::sleep_for(10ms);
            }
          }
          break;
        case 1:
          if (!opts.agent_only && !opts.no_service) {
            stats.worker_type = "ipc_direct";
            RunIpcWorker(stats, opts);
          } else {
            stats.worker_type = "idle";
            while (!g_stop.load(std::memory_order_relaxed)) {
              std::this_thread::sleep_for(10ms);
            }
          }
          break;
        case 2:
          stats.worker_type = "file_churn";
          RunChurnWorker(stats, opts);
          break;
        case 3:
          stats.worker_type = "service_status";
          RunStatusWorker(stats, opts);
          break;
        case 4:
          if (!opts.no_service) {
            stats.worker_type = "watchdog";
            RunWatchdogWorker(stats, opts);
          } else {
            stats.worker_type = "idle";
            while (!g_stop.load(std::memory_order_relaxed)) {
              std::this_thread::sleep_for(10ms);
            }
          }
          break;
        case 5:
          if (!opts.no_service) {
            stats.worker_type = "malformed";
            RunMalformedWorker(stats, opts);
          } else {
            stats.worker_type = "idle";
            while (!g_stop.load(std::memory_order_relaxed)) {
              std::this_thread::sleep_for(10ms);
            }
          }
          break;
      }
    });
  }

  // 5. Run for duration.
  std::this_thread::sleep_for(
      std::chrono::seconds(opts.duration_seconds));
  g_stop.store(true, std::memory_order_relaxed);

  // 6. Join threads.
  for (auto& t : threads) {
    if (t.joinable()) {
      t.join();
    }
  }

  // 7. Check service health after run.
  if (!opts.no_service && service_wrapper) {
    if (g_service_hung.load(std::memory_order_relaxed)) {
      g_service_crashed.store(false, std::memory_order_relaxed);
    }
    bool still_running = service_wrapper->IsRunning();
    if (!still_running && !g_service_hung.load()) {
      g_service_crashed.store(true, std::memory_order_relaxed);
    }
  }

  // 8. Build summary.
  RaceSummary summary;
  if (opts.no_service) {
    summary.service_health = "not_tested";
  } else if (g_service_hung.load(std::memory_order_relaxed)) {
    summary.service_health = "hung";
    summary.success = false;
  } else if (g_service_crashed.load(std::memory_order_relaxed)) {
    summary.service_health = "crashed";
    summary.success = false;
  } else {
    summary.service_health = "alive";
  }

  if (g_generation_violations.load(std::memory_order_relaxed) > 0) {
    summary.generation_monotonic = false;
    summary.success = false;
    summary.error_message += "generation regression detected; ";
  }

  for (const auto& w : worker_stats) {
    summary.workers.push_back(w);
    summary.total_operations += w.operations;
    summary.total_failures += w.failures;
    summary.total_busy += w.busy_responses;
    summary.total_connect_failures += w.connect_failures;
  }

  if (summary.total_failures > 0) {
    summary.success = false;
  }

  // 9. Print summary.
  PrintJsonSummary(summary);

  // Cleanup.
  service_wrapper.reset();
  fs::remove_all(tmp);

  return summary.success ? 0 : 1;
}
