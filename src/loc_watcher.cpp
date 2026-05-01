#include "loc_watcher.h"

#include <chrono>
#include <cctype>
#include <iostream>
#include <mutex>
#include <thread>
#include <unordered_set>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace loc {

#ifdef _WIN32

namespace {

class WinHandle {
 public:
  WinHandle() = default;
  explicit WinHandle(HANDLE handle) : handle_(handle) {}
  ~WinHandle() { Close(); }

  WinHandle(const WinHandle&) = delete;
  WinHandle& operator=(const WinHandle&) = delete;

  WinHandle(WinHandle&& other) noexcept : handle_(other.handle_) {
    other.handle_ = INVALID_HANDLE_VALUE;
  }
  WinHandle& operator=(WinHandle&& other) noexcept {
    if (this != &other) {
      Close();
      handle_ = other.handle_;
      other.handle_ = INVALID_HANDLE_VALUE;
    }
    return *this;
  }

  HANDLE get() const { return handle_; }
  bool valid() const {
    return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr;
  }

  void Close() {
    if (handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

 private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
};

std::string Utf16ToUtf8(const WCHAR* wstr, int len) {
  if (len <= 0) return {};
  int size_needed =
      WideCharToMultiByte(CP_UTF8, 0, wstr, len, nullptr, 0, nullptr, nullptr);
  if (size_needed <= 0) return {};
  std::string result(size_needed, 0);
  WideCharToMultiByte(CP_UTF8, 0, wstr, len, &result[0], size_needed, nullptr,
                      nullptr);
  return result;
}

std::wstring Utf8ToUtf16(const std::string& str) {
  if (str.empty()) return {};
  int size_needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(),
                                        static_cast<int>(str.size()), nullptr, 0);
  if (size_needed <= 0) return {};
  std::wstring result(size_needed, 0);
  MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()),
                      &result[0], size_needed);
  return result;
}

bool ShouldSkipWatchPath(const std::string& path) {
  std::string normalized;
  normalized.reserve(path.size());
  for (char c : path) {
    if (c == '\\') {
      normalized += '/';
    } else {
      normalized += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
  }

  auto IsComponent = [](const std::string& p,
                        const std::string& comp) -> bool {
    size_t pos = 0;
    while (true) {
      pos = p.find(comp, pos);
      if (pos == std::string::npos) return false;
      bool before = (pos == 0) || (p[pos - 1] == '/');
      size_t after_pos = pos + comp.size();
      bool after = (after_pos == p.size()) || (p[after_pos] == '/');
      if (before && after) return true;
      ++pos;
    }
  };

  if (IsComponent(normalized, ".loc")) return true;
  if (IsComponent(normalized, ".git")) return true;
  if (IsComponent(normalized, "node_modules")) return true;
  return false;
}

}  // namespace

class FileWatcher::Impl {
 public:
  explicit Impl(const Options& options) : options_(options) {}
  ~Impl() { Stop(); }

  bool Start() {
    std::wstring root_wstr = Utf8ToUtf16(options_.root_path);
    dir_handle_ = WinHandle(CreateFileW(
        root_wstr.c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
        nullptr));
    if (!dir_handle_.valid()) {
      std::cerr << "FileWatcher: Failed to open directory handle.\n";
      return false;
    }

    event_ = WinHandle(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event_.valid()) {
      std::cerr << "FileWatcher: Failed to create event.\n";
      return false;
    }

    overlapped_ = {};
    overlapped_.hEvent = event_.get();
    buffer_.resize(64 * 1024);

    running_ = true;
    thread_ = std::thread([this]() { WatcherThread(); });
    return true;
  }

  void Stop() {
    bool expected = false;
    if (!stop_requested_.compare_exchange_strong(expected, true)) {
      return;
    }
    if (event_.valid()) {
      SetEvent(event_.get());
    }
    if (dir_handle_.valid()) {
      CancelIoEx(dir_handle_.get(), &overlapped_);
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    running_ = false;
  }

  bool IsRunning() const { return running_.load(); }

  void NotifyChange(const std::string& relative_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.insert(relative_path);
    last_event_ = std::chrono::steady_clock::now();
  }

 private:
  void WatcherThread() {
    while (!stop_requested_.load()) {
      ResetEvent(event_.get());

      BOOL ok = ReadDirectoryChangesW(
          dir_handle_.get(), buffer_.data(),
          static_cast<DWORD>(buffer_.size()),
          TRUE,  // bWatchSubtree
          FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
              FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE,
          nullptr, &overlapped_, nullptr);

      if (!ok) {
        DWORD err = GetLastError();
        if (err == ERROR_NOTIFY_ENUM_DIR) {
          HandleOverflow();
          MaybeFlushPending();
          continue;
        }
        if (err != ERROR_IO_PENDING) {
          std::cerr << "FileWatcher: ReadDirectoryChangesW failed: " << err
                    << "\n";
          break;
        }
      }

      DWORD wait_result = WaitForSingleObject(event_.get(), 100);
      if (wait_result == WAIT_TIMEOUT) {
        MaybeFlushPending();
        continue;
      }
      if (wait_result != WAIT_OBJECT_0) {
        break;
      }

      if (stop_requested_.load()) {
        break;
      }

      DWORD transferred = 0;
      BOOL got =
          GetOverlappedResult(dir_handle_.get(), &overlapped_, &transferred, FALSE);

      if (!got) {
        DWORD err = GetLastError();
        if (err == ERROR_OPERATION_ABORTED) {
          break;
        }
        if (err == ERROR_NOTIFY_ENUM_DIR) {
          HandleOverflow();
        } else {
          std::cerr << "FileWatcher: GetOverlappedResult failed: " << err
                    << "\n";
          break;
        }
      } else if (transferred > 0) {
        ProcessBuffer(transferred);
      }

      MaybeFlushPending();
    }

    MaybeFlushPending(true);
  }

  void ProcessBuffer(DWORD bytes_transferred) {
    std::lock_guard<std::mutex> lock(mutex_);
    uint8_t* ptr = buffer_.data();
    while (true) {
      FILE_NOTIFY_INFORMATION* info =
          reinterpret_cast<FILE_NOTIFY_INFORMATION*>(ptr);
      int name_len = static_cast<int>(info->FileNameLength / sizeof(WCHAR));
      std::string path = Utf16ToUtf8(info->FileName, name_len);
      for (char& c : path) {
        if (c == '\\') c = '/';
      }

      if (!ShouldSkipWatchPath(path)) {
        pending_.insert(std::move(path));
      }

      if (info->NextEntryOffset == 0) break;
      ptr += info->NextEntryOffset;
    }
    last_event_ = std::chrono::steady_clock::now();
  }

  void HandleOverflow() {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.clear();
    overflow_ = true;
    last_event_ = std::chrono::steady_clock::now();
  }

  void MaybeFlushPending(bool force = false) {
    std::vector<std::string> changes;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (pending_.empty() && !overflow_) return;

      auto now = std::chrono::steady_clock::now();
      auto elapsed =
          std::chrono::duration_cast<std::chrono::milliseconds>(now - last_event_)
              .count();
      if (!force && static_cast<uint32_t>(elapsed) < options_.settle_ms) {
        return;
      }

      if (overflow_) {
        overflow_ = false;
        pending_.clear();
        // Empty vector signals overflow
      } else {
        changes.assign(pending_.begin(), pending_.end());
        pending_.clear();
      }
    }

    if (options_.on_changes) {
      options_.on_changes(std::move(changes));
    }
  }

  Options options_;
  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> running_{false};

  WinHandle dir_handle_;
  WinHandle event_;
  OVERLAPPED overlapped_ = {};
  std::vector<uint8_t> buffer_;

  std::thread thread_;
  std::mutex mutex_;
  std::unordered_set<std::string> pending_;
  std::chrono::steady_clock::time_point last_event_;
  bool overflow_ = false;
};

#else

class FileWatcher::Impl {
 public:
  explicit Impl(const Options& options) : options_(options) {}
  ~Impl() = default;

  bool Start() {
    std::cerr << "FileWatcher: Linux watcher is not yet implemented.\n";
    return false;
  }

  void Stop() {}

  bool IsRunning() const { return false; }

  void NotifyChange(const std::string& /*relative_path*/) {}

 private:
  Options options_;
};

#endif

FileWatcher::FileWatcher(const Options& options)
    : options_(options), impl_(std::make_unique<Impl>(options_)) {}

FileWatcher::~FileWatcher() = default;

bool FileWatcher::Start() {
  if (running_.load()) return true;
  if (impl_->Start()) {
    running_.store(true);
    return true;
  }
  return false;
}

void FileWatcher::Stop() {
  if (!running_.load()) return;
  stop_requested_.store(true);
  impl_->Stop();
  running_.store(false);
}

bool FileWatcher::IsRunning() const { return running_.load(); }

void FileWatcher::NotifyChange(const std::string& relative_path) {
  if (impl_) {
    impl_->NotifyChange(relative_path);
  }
}

}  // namespace loc
