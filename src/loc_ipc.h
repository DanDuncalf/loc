#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace loc {

// Abstract IPC connection (server-side accepted connection).
class IpcConnection {
 public:
  virtual ~IpcConnection();
  virtual bool IsConnected() const = 0;
  virtual bool Send(const std::string& data) = 0;
  virtual bool ReceiveLine(std::string& out_line) = 0;
  virtual void Close() = 0;
};

// Server-side IPC listener.
class IpcServer {
 public:
  virtual ~IpcServer();
  virtual bool Start(const std::string& endpoint) = 0;
  virtual void Stop() = 0;
  virtual IpcConnection* AcceptConnection() = 0;
  virtual bool IsRunning() const = 0;
};

// Client-side IPC connection.
class IpcClient {
 public:
  virtual ~IpcClient();
  virtual bool Connect(const std::string& endpoint) = 0;
  virtual bool Send(const std::string& data) = 0;
  virtual bool ReceiveLine(std::string& out_line) = 0;
  virtual void Disconnect() = 0;
};

// Factory functions.
std::unique_ptr<IpcServer> CreateIpcServer();
std::unique_ptr<IpcClient> CreateIpcClient();

// Generate a default endpoint name for a given project root.
std::string DefaultEndpointForRoot(const std::string& root_path);

}  // namespace loc
