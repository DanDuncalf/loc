// Phase 4 unit tests: IPC and ServiceRuntime
// Compile with:
// cl /std:c++17 /W3 /EHsc /Fe:tests\test_phase4.exe tests\test_phase4.cpp src\loc_service.cpp src\loc_ipc.cpp src\loc_agent.cpp src\loc_builder.cpp src\loc_scanner.cpp src\loc_manifest.cpp src\loc_persist.cpp src\loc_index.cpp src\loc_arena.cpp

#include <iostream>
#include <fstream>
#include <filesystem>
#include <string>
#include <thread>
#include <chrono>
#include <atomic>
#include <cassert>

#include "../src/loc_ipc.h"
#include "../src/loc_service.h"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

static std::atomic<int> g_failures{0};

void Report(bool passed, const char* name) {
    std::cout << (passed ? "PASS" : "FAIL") << ": " << name << std::endl;
    if (!passed) ++g_failures;
}

// ------------------------------------------------------------------
// IPC tests
// ------------------------------------------------------------------

void TestIpcRoundtrip() {
    const char* pipeName = "\\\\.\\pipe\\loc_test_roundtrip";
    auto server = loc::CreateIpcServer();
    bool started = server->Start(pipeName);
    if (!started) {
        Report(false, "TestIpcRoundtrip (server start)");
        return;
    }

    std::string serverResponse;
    std::thread serverThread([&server, &serverResponse]() {
        loc::IpcConnection* conn = server->AcceptConnection();
        if (!conn) return;
        std::string line;
        if (conn->ReceiveLine(line)) {
            serverResponse = line;
            conn->Send(line + "\n");
        }
        delete conn;
    });

    std::this_thread::sleep_for(100ms);
    auto client = loc::CreateIpcClient();
    bool connected = client->Connect(pipeName);
    if (!connected) {
        Report(false, "TestIpcRoundtrip (client connect)");
        server->Stop();
        serverThread.join();
        return;
    }

    client->Send("hello\n");
    std::string response;
    bool received = client->ReceiveLine(response);

    bool pass = received && response == "hello";
    Report(pass, "TestIpcRoundtrip");

    client->Disconnect();
    client->Disconnect();
    server->Stop();
    serverThread.join();
}

void TestIpcMultipleMessages() {
    const char* pipeName = "\\\\.\\pipe\\loc_test_multi";
    auto server = loc::CreateIpcServer();
    bool started = server->Start(pipeName);
    if (!started) {
        Report(false, "TestIpcMultipleMessages (server start)");
        return;
    }

    std::thread serverThread([&server]() {
        loc::IpcConnection* conn = server->AcceptConnection();
        if (!conn) return;
        for (int i = 0; i < 3; ++i) {
            std::string line;
            if (conn->ReceiveLine(line)) {
                conn->Send(line + "\n");
            }
        }
        delete conn;
    });

    std::this_thread::sleep_for(100ms);
    auto client = loc::CreateIpcClient();
    bool connected = client->Connect(pipeName);
    if (!connected) {
        Report(false, "TestIpcMultipleMessages (client connect)");
        server->Stop();
        serverThread.join();
        return;
    }

    bool pass = true;
    for (int i = 0; i < 3; ++i) {
        std::string msg = "msg" + std::to_string(i);
        client->Send(msg + "\n");
        std::string response;
        if (!client->ReceiveLine(response) || response != msg) {
            pass = false;
            break;
        }
    }
    Report(pass, "TestIpcMultipleMessages");

    client->Disconnect();
    server->Stop();
    serverThread.join();
}

// ------------------------------------------------------------------
// Service lifecycle tests
// ------------------------------------------------------------------

fs::path MakeTempDir(const char* prefix) {
    fs::path tmp = fs::temp_directory_path() / (std::string(prefix) + "_loc_test");
    if (fs::exists(tmp)) fs::remove_all(tmp);
    fs::create_directories(tmp);
    return tmp;
}

void TestServiceStartStop() {
    fs::path tmp = MakeTempDir("startstop");
    std::ofstream f(tmp / "file.cpp");
    f << "void main() {}\n";
    f.close();

    loc::ServiceRuntime::Options opts;
    opts.root_path = tmp.string();
    opts.init_if_missing = true;
    loc::ServiceRuntime* service = new loc::ServiceRuntime(opts);

    std::thread t([service]() { service->Run(); });
    std::this_thread::sleep_for(100ms);

    bool lockExists = fs::exists(tmp / ".LOC" / "service" / "lock");
    bool endpointExists = fs::exists(tmp / ".LOC" / "service" / "endpoint.txt");

    service->Stop();
    t.join();

    bool lockRemoved = !fs::exists(tmp / ".LOC" / "service" / "lock");

    Report(lockExists && endpointExists && lockRemoved, "TestServiceStartStop");

    delete service;
    fs::remove_all(tmp);
}

void TestServiceQueryViaIpc() {
    fs::path tmp = MakeTempDir("queryipc");
    std::ofstream f(tmp / "file.cpp");
    f << "void foo() {}\n";
    f.close();

    loc::ServiceRuntime::Options opts;
    opts.root_path = tmp.string();
    opts.init_if_missing = true;
    loc::ServiceRuntime* service = new loc::ServiceRuntime(opts);

    std::thread t([service]() { service->Run(); });
    std::this_thread::sleep_for(150ms);

    fs::path endpointPath = tmp / ".LOC" / "service" / "endpoint.txt";
    bool pass = false;
    if (fs::exists(endpointPath)) {
        std::ifstream ep(endpointPath);
        std::string endpoint;
        std::getline(ep, endpoint);
        ep.close();

        auto client = loc::CreateIpcClient();
        if (client->Connect(endpoint)) {
            std::string request = R"({"version":"1","request_id":"t1","command":"query","payload":{"symbols":["foo"],"kind":"symbol","json":true}})";
            client->Send(request + "\n");
            std::string response;
            while (client->ReceiveLine(response)) {
                if (response.find("\"symbol_found\":true") != std::string::npos) {
                    pass = true;
                    break;
                }
            }
        }
        client->Disconnect();
    }

    service->Stop();
    t.join();

    Report(pass, "TestServiceQueryViaIpc");
    fs::remove_all(tmp);
}

// ------------------------------------------------------------------
// Integration tests
// ------------------------------------------------------------------

void TestServiceFallback() {
    fs::path tmp = MakeTempDir("fallback");
    bool running = loc::IsServiceRunning(tmp.string());
    Report(!running, "TestServiceFallback");
    fs::remove_all(tmp);
}

void TestServiceEndpoint() {
    fs::path tmp = MakeTempDir("endpoint");
    std::ofstream f(tmp / "file.cpp");
    f << "void bar() {}\n";
    f.close();

    loc::ServiceRuntime::Options opts;
    opts.root_path = tmp.string();
    opts.init_if_missing = true;
    loc::ServiceRuntime* service = new loc::ServiceRuntime(opts);

    std::thread t([service]() { service->Run(); });
    std::this_thread::sleep_for(100ms);

    std::string endpoint = loc::GetServiceEndpoint(tmp.string());

    fs::path endpointPath = tmp / ".LOC" / "service" / "endpoint.txt";
    std::string fromFile;
    if (fs::exists(endpointPath)) {
        std::ifstream ep(endpointPath);
        std::getline(ep, fromFile);
    }

    bool pass = !endpoint.empty() && endpoint == fromFile;
    Report(pass, "TestServiceEndpoint");

    service->Stop();
    t.join();
    delete service;
    fs::remove_all(tmp);
}

// ------------------------------------------------------------------
// main
// ------------------------------------------------------------------

int main() {
    std::cout << "========================================" << std::endl;
    std::cout << "Phase 4 Unit Tests" << std::endl;
    std::cout << "========================================" << std::endl;

    TestIpcRoundtrip();
    TestIpcMultipleMessages();
    TestServiceStartStop();
    TestServiceQueryViaIpc();
    TestServiceFallback();
    TestServiceEndpoint();

    std::cout << "========================================" << std::endl;
    if (g_failures == 0) {
        std::cout << "All tests PASSED!" << std::endl;
        return 0;
    } else {
        std::cout << g_failures << " test(s) FAILED!" << std::endl;
        return 1;
    }
}
