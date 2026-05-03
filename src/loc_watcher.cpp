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
#else
#include <dirent.h>
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace loc {

namespace {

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
    state_.store(IndexState::kReady);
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
  IndexState GetState() const { return state_.load(); }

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
    state_.store(IndexState::kDegraded);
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
      state_.store(IndexState::kRepairing);
      options_.on_changes(std::move(changes));
      state_.store(IndexState::kReady);
    }
  }

  Options options_;
  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> running_{false};
  std::atomic<IndexState> state_{IndexState::kBuilding};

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

namespace {

class InotifyFd {
 public:
  InotifyFd() = default;
  explicit InotifyFd(int fd) : fd_(fd) {}
  ~InotifyFd() { Close(); }

  InotifyFd(const InotifyFd&) = delete;
  InotifyFd& operator=(const InotifyFd&) = delete;

  InotifyFd(InotifyFd&& other) noexcept : fd_(other.fd_) {
    other.fd_ = -1;
  }
  InotifyFd& operator=(InotifyFd&& other) noexcept {
    if (this != &other) {
      Close();
      fd_ = other.fd_;
      other.fd_ = -1;
    }
    return *this;
  }

  int get() const { return fd_; }
  bool valid() const { return fd_ >= 0; }

  void Close() {
    if (fd_ >= 0) {
      close(fd_);
      fd_ = -1;
    }
  }

 private:
  int fd_ = -1;
};

}  // namespace

class FileWatcher::Impl {
 public:
  explicit Impl(const Options& options) : options_(options) {}
  ~Impl() { Stop(); }

  bool Start() {
    fd_ = InotifyFd(inotify_init1(IN_NONBLOCK | IN_CLOEXEC));
    if (!fd_.valid()) {
      std::cerr << "FileWatcher: inotify_init1 failed.\n";
      return false;
    }
    if (!AddWatchesRecursive(options_.root_path)) {
      return false;
    }
    state_.store(IndexState::kReady);
    running_ = true;
    thread_ = std::thread([this]() { WatcherThread(); });
    return true;
  }

  void Stop() {
    bool expected = false;
    if (!stop_requested_.compare_exchange_strong(expected, true)) {
      return;
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    running_ = false;
    fd_.Close();
    {
      std::lock_guard<std::mutex> lock(wd_mutex_);
      wd_to_path_.clear();
    }
  }

  bool IsRunning() const { return running_.load(); }
  IndexState GetState() const { return state_.load(); }

  void NotifyChange(const std::string& relative_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.insert(relative_path);
    last_event_ = std::chrono::steady_clock::now();
  }

 private:
  bool AddWatchesRecursive(const std::string& path) {
    std::string rel = MakeRelative(path);
    if (!rel.empty() && ShouldSkipWatchPath(rel)) {
      return true;
    }

    int wd = inotify_add_watch(
        fd_.get(), path.c_str(),
        IN_CREATE | IN_DELETE | IN_MODIFY | IN_MOVED_FROM | IN_MOVED_TO |
            IN_DELETE_SELF | IN_ATTRIB);
    if (wd < 0) {
      std::cerr << "FileWatcher: inotify_add_watch failed for " << path
                << "\n";
      return false;
    }

    {
      std::lock_guard<std::mutex> lock(wd_mutex_);
      wd_to_path_[wd] = path;
    }

    DIR* dir = opendir(path.c_str());
    if (!dir) {
      return true;
    }
    struct DirCloser {
      DIR* d;
      ~DirCloser() {
        if (d) closedir(d);
      }
    } dir_closer{dir};

    while (struct dirent* entry = readdir(dir)) {
      if (strcmp(entry->d_name, ".") == 0 ||
          strcmp(entry->d_name, "..") == 0) {
        continue;
      }
      std::string child = path + "/" + entry->d_name;
      struct stat st;
      if (stat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        if (!AddWatchesRecursive(child)) {
          return false;
        }
      }
    }
    return true;
  }

  void WatcherThread() {
    std::vector<uint8_t> buffer(4096);
    while (!stop_requested_.load()) {
      struct pollfd pfd;
      pfd.fd = fd_.get();
      pfd.events = POLLIN;
      int ret = poll(&pfd, 1, 100);
      if (ret < 0) {
        if (errno == EINTR) continue;
        std::cerr << "FileWatcher: poll failed: " << errno << "\n";
        break;
      }
      if (ret == 0) {
        MaybeFlushPending();
        continue;
      }

      if (stop_requested_.load()) break;

      ssize_t n = read(fd_.get(), buffer.data(), buffer.size());
      if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          MaybeFlushPending();
          continue;
        }
        std::cerr << "FileWatcher: read failed: " << errno << "\n";
        break;
      }
      if (n > 0) {
        ProcessEvents(buffer.data(), static_cast<size_t>(n));
      }
      MaybeFlushPending();
    }
    MaybeFlushPending(true);
  }

  void ProcessEvents(const uint8_t* data, size_t len) {
    std::lock_guard<std::mutex> lock(mutex_);
    size_t i = 0;
    while (i < len) {
      if (i + sizeof(struct inotify_event) > len) break;
      const struct inotify_event* event =
          reinterpret_cast<const struct inotify_event*>(data + i);
      size_t event_size = sizeof(struct inotify_event) + event->len;
      if (i + event_size > len) break;

      if (event->mask & IN_Q_OVERFLOW) {
        overflow_ = true;
        state_.store(IndexState::kDegraded);
        last_event_ = std::chrono::steady_clock::now();
        i += event_size;
        continue;
      }

      std::string abs_path;
      {
        std::lock_guard<std::mutex> wd_lock(wd_mutex_);
        auto it = wd_to_path_.find(event->wd);
        if (it != wd_to_path_.end()) {
          abs_path = it->second;
        }
      }

      if (!abs_path.empty() && event->len > 0) {
        abs_path += "/";
        abs_path += event->name;
      }

      if (!abs_path.empty()) {
        std::string rel = MakeRelative(abs_path);
        if (!ShouldSkipWatchPath(rel)) {
          pending_.insert(std::move(rel));
        }
      }

      if ((event->mask & IN_CREATE) && (event->mask & IN_ISDIR)) {
        if (abs_path.empty() && event->len > 0) {
          std::lock_guard<std::mutex> wd_lock(wd_mutex_);
          auto it = wd_to_path_.find(event->wd);
          if (it != wd_to_path_.end()) {
            abs_path = it->second + "/" + event->name;
          }
        }
        if (!abs_path.empty()) {
          std::string rel = MakeRelative(abs_path);
          if (!ShouldSkipWatchPath(rel)) {
            AddWatchesRecursive(abs_path);
          }
        }
      }

      if ((event->mask & IN_DELETE_SELF) || (event->mask & IN_IGNORED)) {
        std::lock_guard<std::mutex> wd_lock(wd_mutex_);
        wd_to_path_.erase(event->wd);
      }

      i += event_size;
    }
    if (i > 0) {
      last_event_ = std::chrono::steady_clock::now();
    }
  }

  std::string MakeRelative(const std::string& abs_path) const {
    if (abs_path.size() >= options_.root_path.size() + 1 &&
        abs_path.compare(0, options_.root_path.size(), options_.root_path) ==
            0 &&
        abs_path[options_.root_path.size()] == '/') {
      return abs_path.substr(options_.root_path.size() + 1);
    }
    if (abs_path == options_.root_path) {
      return "";
    }
    return abs_path;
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
      state_.store(IndexState::kRepairing);
      options_.on_changes(std::move(changes));
      state_.store(IndexState::kReady);
    }
  }

  Options options_;
  std::atomic<bool> stop_requested_{false};
  std::atomic<bool> running_{false};
  std::atomic<IndexState> state_{IndexState::kBuilding};

  InotifyFd fd_;
  std::thread thread_;
  std::mutex mutex_;
  std::mutex wd_mutex_;
  std::unordered_map<int, std::string> wd_to_path_;
  std::unordered_set<std::string> pending_;
  std::chrono::steady_clock::time_point last_event_;
  bool overflow_ = false;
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

IndexState FileWatcher::GetState() const {
  if (!impl_) return IndexState::kBuilding;
  return impl_->GetState();
}

void FileWatcher::NotifyChange(const std::string& relative_path) {
  if (impl_) {
    impl_->NotifyChange(relative_path);
  }
}

}  // namespace loc
