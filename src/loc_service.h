#pragma once

#include "loc_arena.h"
#include "loc_index.h"
#include "loc_schema.h"

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>
#include <unordered_map>

namespace loc {

// -------------------------------------------------------------------
// Immutable index snapshot used for concurrent queries.
// -------------------------------------------------------------------
struct LoadedIndex {
  ArenaAllocator arena;
  StringPool pool{arena};
  SymbolIndex index{arena};
  std::vector<FileEntry> file_entries;
  std::string file_strings;
  // Fast lookup: symbol text -> string_id (avoids Intern() during queries).
  std::unordered_map<std::string, StringId> string_id_by_text;
};

// -------------------------------------------------------------------
// Service health status
// -------------------------------------------------------------------
enum class ServiceStatus {
  kNotRunning,
  kRunning,
  kStaleLock,
  kVersionMismatch,
  kUnresponsive,
};

struct ServiceStatusResult {
  ServiceStatus status = ServiceStatus::kNotRunning;
  std::string endpoint;
  std::string error_message;
};

const char* ServiceStatusToString(ServiceStatus status);

// Full endpoint-based status check (reads lock, validates PID, pings endpoint).
ServiceStatusResult CheckServiceStatus(const std::string& root_path);

// -------------------------------------------------------------------
// IPC forward declarations
// -------------------------------------------------------------------
class FileWatcher;
class IpcConnection;
class IpcServer;

// -------------------------------------------------------------------
// ServiceRuntime
// -------------------------------------------------------------------
class ServiceRuntime {
 public:
  struct Options {
    std::string root_path;
    bool init_if_missing = false;
    bool watch = false;
    int threads = 4;
    std::string endpoint;  // if empty, use default
  };

  explicit ServiceRuntime(const Options& options);
  ~ServiceRuntime();

  // Start the service: load index, start IPC server, enter service loop.
  // Blocks until Stop() is called or a fatal error occurs.
  void Run();

  // Request graceful shutdown. Thread-safe.
  void Stop();

  // Check if service is currently running.
  bool IsRunning() const;

 private:
  Options options_;
  std::atomic<bool> running_{false};
  std::atomic<bool> stop_requested_{false};
  IpcServer* server_ = nullptr;
  FileWatcher* watcher_ = nullptr;

  // Snapshot
  std::shared_ptr<const LoadedIndex> active_snapshot_;
  mutable std::mutex snapshot_mutex_;

  // Worker pool
  struct WorkItem {
    std::unique_ptr<IpcConnection> connection;
    std::string request_line;
  };
  std::queue<WorkItem> work_queue_;
  std::mutex queue_mutex_;
  std::condition_variable queue_cv_;
  std::vector<std::thread> workers_;
  static constexpr size_t kMaxQueueDepth = 64;

  // Background rebuild thread
  std::thread rebuild_thread_;
  std::atomic<bool> rebuild_requested_{false};

  bool WriteServiceLock();
  bool RemoveServiceLock();
  bool WriteEndpoint(const std::string& endpoint);
  bool LoadOrBuildIndex();

  bool LoadSnapshot();
  void PublishSnapshot(std::shared_ptr<const LoadedIndex> snapshot);
  std::shared_ptr<const LoadedIndex> GetSnapshot() const;

  // Parse request, dispatch to agent logic, return exit code.
  // Output is written to the provided stream.
  int HandleRequest(const std::string& request_json, std::ostream& out);

  void WorkerLoop();
  void RebuildLoop();
  void ProcessConnection(std::unique_ptr<IpcConnection> conn,
                         const std::string& request_line);
};

// Convenience wrappers
bool IsServiceRunning(const std::string& root_path);
std::string GetServiceEndpoint(const std::string& root_path);
std::string DefaultEndpointForRoot(const std::string& root_path);

}  // namespace loc
