#pragma once

#include <atomic>
#include <string>

namespace loc {

class FileWatcher;
class IpcServer;

class ServiceRuntime {
 public:
  struct Options {
    std::string root_path;
    bool init_if_missing = false;
    bool watch = false;  // stub for Phase 5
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

  bool WriteServiceLock();
  bool RemoveServiceLock();
  bool WriteEndpoint(const std::string& endpoint);
  bool LoadOrBuildIndex();
  void HandleRequest(const std::string& request_json);
};

// Check if a service appears to be running for the given root.
bool IsServiceRunning(const std::string& root_path);

// Get the endpoint path for the given root.
std::string GetServiceEndpoint(const std::string& root_path);

}  // namespace loc
