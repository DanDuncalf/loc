#include "src/loc_ipc.h"
#include "src/loc_service.h"

#include <cstring>
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
  if (argc < 2) {
    std::cerr << "Usage: loc_service <start|stop|status> [root] [options]\n";
    return 1;
  }

  std::string cmd = argv[1];
  std::string root = ".";
  bool init = false;
  bool watch = false;
  int threads = 4;
  std::string endpoint;

  // Parse args
  for (int i = 2; i < argc; ++i) {
    std::string arg = argv[i];
    if (arg == "-init" || arg == "--init") {
      init = true;
    } else if (arg == "--watch") {
      watch = true;
    } else if (arg.rfind("--threads=", 0) == 0) {
      threads = std::stoi(arg.substr(10));
    } else if (arg.rfind("--endpoint=", 0) == 0) {
      endpoint = arg.substr(11);
    } else if (arg[0] != '-') {
      root = arg;
    }
  }

  if (cmd == "start") {
    loc::ServiceRuntime::Options opts;
    opts.root_path = root;
    opts.init_if_missing = init;
    opts.watch = watch;
    opts.threads = threads;
    opts.endpoint = endpoint;
    loc::ServiceRuntime service(opts);
    service.Run();
    return 0;
  } else if (cmd == "stop") {
    if (!loc::IsServiceRunning(root)) {
      std::cout << "Service is not running.\n";
      return 0;
    }
    std::string ep = loc::GetServiceEndpoint(root);
    auto client = loc::CreateIpcClient();
    if (!client->Connect(ep)) {
      std::cerr << "Failed to connect to service.\n";
      return 1;
    }
    client->Send(
        "{\"version\":\"1\",\"request_id\":\"stop\",\"command\":\"quit\","
        "\"payload\":{}}\n");
    std::string response;
    client->ReceiveLine(response);
    std::cout << "Service stopped.\n";
    return 0;
  } else if (cmd == "status") {
    if (loc::IsServiceRunning(root)) {
      std::string ep = loc::GetServiceEndpoint(root);
      std::cout << "Service is running. Endpoint: " << ep << "\n";
      // Try to ping
      auto client = loc::CreateIpcClient();
      if (client->Connect(ep)) {
        client->Send(
            "{\"version\":\"1\",\"request_id\":\"ping\","
            "\"command\":\"check\",\"payload\":{}}\n");
        std::string response;
        if (client->ReceiveLine(response)) {
          std::cout << "Ping response: " << response << "\n";
        }
      }
    } else {
      std::cout << "Service is not running.\n";
    }
    return 0;
  } else {
    std::cerr << "Unknown command: " << cmd << "\n";
    return 1;
  }
}
