#pragma once

#include "loc_schema.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace loc {

class FileWatcher {
 public:
  struct Options {
    std::string root_path;
    // Callback invoked after the settle window with the list of changed
    // relative paths.
    std::function<void(std::vector<std::string>)> on_changes;
    uint32_t settle_ms = 200;
  };

  explicit FileWatcher(const Options& options);
  ~FileWatcher();

  // Start watching. Returns true on success.
  bool Start();

  // Stop watching. Thread-safe.
  void Stop();

  bool IsRunning() const;

  IndexState GetState() const;

  // Manual notification for testing.
  void NotifyChange(const std::string& relative_path);

 private:
  Options options_;
  std::atomic<bool> running_{false};
  std::atomic<bool> stop_requested_{false};

  // Internal event queue and coalescing logic
  class Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace loc
