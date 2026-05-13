#include "loc_ipc.h"

#include "loc/format_constants.h"

#include <algorithm>
#include <filesystem>
#include <limits>
#include <sstream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace loc {

namespace {

uint64_t ComputeFnv1aHash(const std::string& content) {
  constexpr uint64_t kOffsetBasis = 14695981039346656037ULL;
  constexpr uint64_t kPrime = 1099511628211ULL;
  uint64_t hash = kOffsetBasis;
  for (unsigned char byte : content) {
    hash ^= static_cast<uint64_t>(byte);
    hash *= kPrime;
  }
  return hash;
}

// -------------------------------------------------------------------
// Line buffering helper
// -------------------------------------------------------------------
struct LineBuffer {
  std::string buffer;
  size_t offset = 0;

  bool ExtractLine(std::string& out_line) {
    auto start = buffer.begin() + static_cast<std::ptrdiff_t>(offset);
    auto it = std::find(start, buffer.end(), '\n');
    if (it != buffer.end()) {
      size_t len = static_cast<size_t>(it - start);
      out_line.append(buffer.data() + offset, len);
      offset += len + 1;
      if (offset > 4096) {
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(offset));
        offset = 0;
      }
      return true;
    }
    return false;
  }

  void Compact() {
    if (offset > 0) {
      buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(offset));
      offset = 0;
    }
  }

  void Append(const char* data, size_t len) { buffer.append(data, len); }
};

#ifdef _WIN32

// -------------------------------------------------------------------
// Windows named pipe implementations
// -------------------------------------------------------------------

bool ReadLineFromHandle(HANDLE handle, LineBuffer& lb, std::string& out_line) {
  out_line.clear();
  while (true) {
    if (lb.ExtractLine(out_line)) {
      return true;
    }
    lb.Compact();

    char temp[65536];
    DWORD bytes_read = 0;
    BOOL ok = ReadFile(handle, temp, sizeof(temp), &bytes_read, nullptr);
    if (!ok || bytes_read == 0) {
      if (!lb.buffer.empty()) {
        out_line = lb.buffer.substr(lb.offset);
        lb.buffer.clear();
        lb.offset = 0;
        return true;
      }
      return false;
    }
    lb.Append(temp, bytes_read);
  }
}

class NamedPipeConnection : public IpcConnection {
 public:
  explicit NamedPipeConnection(HANDLE handle) : handle_(handle) {}
  ~NamedPipeConnection() override { Close(); }

  bool IsConnected() const override { return handle_ != INVALID_HANDLE_VALUE; }

  bool Send(const std::string& data) override {
    if (handle_ == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    return WriteFile(handle_, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) != 0;
  }

  bool ReceiveLine(std::string& out_line) override {
    if (handle_ == INVALID_HANDLE_VALUE) return false;
    return ReadLineFromHandle(handle_, line_buffer_, out_line);
  }

  void Close() override {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

 private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
  LineBuffer line_buffer_;
};

class NamedPipeServer : public IpcServer {
 public:
  ~NamedPipeServer() override { Stop(); }

  bool Start(const std::string& endpoint) override {
    endpoint_ = endpoint;
    running_ = true;
    return true;
  }

  void Stop() override {
    running_ = false;
    // Create a dummy client connection to unblock ConnectNamedPipe.
    HANDLE hDummy = CreateFileA(
        endpoint_.c_str(), GENERIC_READ | GENERIC_WRITE,
        0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hDummy != INVALID_HANDLE_VALUE) {
      CloseHandle(hDummy);
    }
    if (listen_handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(listen_handle_);
      listen_handle_ = INVALID_HANDLE_VALUE;
    }
  }

  IpcConnection* AcceptConnection() override {
    if (!running_) return nullptr;

    HANDLE hPipe = CreateNamedPipeA(
        endpoint_.c_str(),
        PIPE_ACCESS_DUPLEX,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        PIPE_UNLIMITED_INSTANCES,
        65536,
        65536,
        0,
        nullptr);

    if (hPipe == INVALID_HANDLE_VALUE) return nullptr;
    listen_handle_ = hPipe;

    BOOL connected = ConnectNamedPipe(hPipe, nullptr);
    if (!connected) {
      DWORD err = GetLastError();
      if (err == ERROR_PIPE_CONNECTED) {
        connected = TRUE;
      } else {
        CloseHandle(hPipe);
        listen_handle_ = INVALID_HANDLE_VALUE;
        return nullptr;
      }
    }

    listen_handle_ = INVALID_HANDLE_VALUE;
    return new NamedPipeConnection(hPipe);
  }

  bool IsRunning() const override { return running_; }

 private:
  std::string endpoint_;
  std::atomic<bool> running_{false};
  HANDLE listen_handle_ = INVALID_HANDLE_VALUE;
};

class NamedPipeClient : public IpcClient {
 public:
  ~NamedPipeClient() override { Disconnect(); }

  bool Connect(const std::string& endpoint) override {
    HANDLE hPipe = CreateFileA(
        endpoint.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr);
    if (hPipe == INVALID_HANDLE_VALUE) return false;

    DWORD mode = PIPE_READMODE_BYTE;
    SetNamedPipeHandleState(hPipe, &mode, nullptr, nullptr);
    handle_ = hPipe;
    return true;
  }

  bool Send(const std::string& data) override {
    if (handle_ == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    return WriteFile(handle_, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) != 0;
  }

  bool ReceiveLine(std::string& out_line) override {
    if (handle_ == INVALID_HANDLE_VALUE) return false;
    return ReadLineFromHandle(handle_, line_buffer_, out_line);
  }

  void Disconnect() override {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

 private:
  HANDLE handle_ = INVALID_HANDLE_VALUE;
  LineBuffer line_buffer_;
};

#else

// -------------------------------------------------------------------
// Linux stubs
// -------------------------------------------------------------------
class StubConnection : public IpcConnection {
 public:
  bool IsConnected() const override { return false; }
  bool Send(const std::string&) override { return false; }
  bool ReceiveLine(std::string&) override { return false; }
  void Close() override {}
};

class StubIpcServer : public IpcServer {
 public:
  bool Start(const std::string&) override { return false; }
  void Stop() override {}
  IpcConnection* AcceptConnection() override { return nullptr; }
  bool IsRunning() const override { return false; }
};

class StubIpcClient : public IpcClient {
 public:
  bool Connect(const std::string&) override { return false; }
  bool Send(const std::string&) override { return false; }
  bool ReceiveLine(std::string&) override { return false; }
  void Disconnect() override {}
};

#endif

}  // namespace

// -------------------------------------------------------------------
// Public interface
// -------------------------------------------------------------------

IpcConnection::~IpcConnection() = default;
IpcServer::~IpcServer() = default;
IpcClient::~IpcClient() = default;

std::unique_ptr<IpcServer> CreateIpcServer() {
#ifdef _WIN32
  return std::make_unique<NamedPipeServer>();
#else
  return std::make_unique<StubIpcServer>();
#endif
}

std::unique_ptr<IpcClient> CreateIpcClient() {
#ifdef _WIN32
  return std::make_unique<NamedPipeClient>();
#else
  return std::make_unique<StubIpcClient>();
#endif
}

std::string DefaultEndpointForRoot(const std::string& root_path) {
  std::string abs = root_path;
  try {
    abs = std::filesystem::absolute(root_path).string();
  } catch (...) {
    // keep as-is
  }
  uint64_t hash = ComputeFnv1aHash(abs);
  std::ostringstream oss;
#ifdef _WIN32
  oss << kIpcWindowsPipePrefix << std::hex << hash;
#else
  oss << kIpcLinuxSocketPrefix << std::hex << hash << ".sock";
#endif
  return oss.str();
}

}  // namespace loc
