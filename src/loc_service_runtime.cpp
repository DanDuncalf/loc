#include "loc_service.h"

#include "loc_agent.h"
#include "loc_builder.h"
#include "loc_ipc.h"
#include "loc_persist.h"
#include "loc_schema.h"
#include "loc_watcher.h"

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace loc {

namespace {

std::string ToAbsolutePath(const std::string& path) {
  try {
    return fs::absolute(path).string();
  } catch (...) {
    return path;
  }
}

// -------------------------------------------------------------------
// Minimal JSON extraction helpers (regex-based, for v1 simplicity)
// -------------------------------------------------------------------

std::string ExtractJsonStringValue(const std::string& json, const std::string& key) {
  std::regex re("\"" + key + "\"\\s*:\\s*\"([^\"]*)\"");
  std::smatch m;
  if (std::regex_search(json, m, re)) {
    return m[1].str();
  }
  return {};
}

bool ExtractJsonBoolValue(const std::string& json, const std::string& key,
                          bool default_val = false) {
  std::regex re("\"" + key + "\"\\s*:\\s*(true|false)");
  std::smatch m;
  if (std::regex_search(json, m, re)) {
    return m[1].str() == "true";
  }
  return default_val;
}

std::optional<uint32_t> ExtractJsonUint32Value(const std::string& json,
                                               const std::string& key) {
  std::regex re("\"" + key + "\"\\s*:\\s*(\\d+)");
  std::smatch m;
  if (std::regex_search(json, m, re)) {
    return static_cast<uint32_t>(std::strtoul(m[1].str().c_str(), nullptr, 10));
  }
  return std::nullopt;
}

std::optional<uint64_t> ExtractJsonUint64Value(const std::string& json,
                                               const std::string& key) {
  std::regex re("\"" + key + "\"\\s*:\\s*(\\d+)");
  std::smatch m;
  if (std::regex_search(json, m, re)) {
    return std::strtoull(m[1].str().c_str(), nullptr, 10);
  }
  return std::nullopt;
}

std::string ExtractJsonPayload(const std::string& json) {
  std::regex payload_re("\"payload\"\\s*:\\s*(\\{)");
  std::smatch m;
  if (!std::regex_search(json, m, payload_re)) return {};
  size_t start = m.position(1);
  size_t depth = 1;
  size_t i = start + 1;
  while (i < json.size() && depth > 0) {
    if (json[i] == '"') {
      ++i;
      while (i < json.size() && json[i] != '"') {
        if (json[i] == '\\' && i + 1 < json.size()) ++i;
        ++i;
      }
      if (i < json.size()) ++i;
    } else {
      if (json[i] == '{') ++depth;
      else if (json[i] == '}') --depth;
      ++i;
    }
  }
  return json.substr(start, i - start);
}

std::vector<std::string> ExtractJsonStringArray(const std::string& json,
                                                const std::string& key) {
  std::vector<std::string> result;
  std::regex key_re("\"" + key + "\"\\s*:\\s*\\[");
  std::smatch m;
  if (!std::regex_search(json, m, key_re)) return result;

  size_t start = m.position() + m.length();
  size_t i = start;
  bool in_string = false;
  std::string current;
  while (i < json.size()) {
    char c = json[i];
    if (!in_string) {
      if (c == '"') {
        in_string = true;
        current.clear();
      } else if (c == ']') {
        break;
      }
    } else {
      if (c == '\\' && i + 1 < json.size()) {
        ++i;
        switch (json[i]) {
          case '"': current += '"'; break;
          case '\\': current += '\\'; break;
          case '/': current += '/'; break;
          case 'b': current += '\b'; break;
          case 'f': current += '\f'; break;
          case 'n': current += '\n'; break;
          case 'r': current += '\r'; break;
          case 't': current += '\t'; break;
          default: current += json[i]; break;
        }
      } else if (c == '"') {
        in_string = false;
        result.push_back(current);
      } else {
        current += c;
      }
    }
    ++i;
  }
  return result;
}

}  // namespace

// -------------------------------------------------------------------
// ServiceRuntime
// -------------------------------------------------------------------

ServiceRuntime::ServiceRuntime(const Options& options) : options_(options) {}

ServiceRuntime::~ServiceRuntime() {
  if (running_) {
    Stop();
  }
}

bool ServiceRuntime::LoadOrBuildIndex() {
  std::string loc_dir = (fs::path(options_.root_path) / ".LOC").string();
  std::string index_path = (fs::path(loc_dir) / kIndexFileName).string();

  if (!fs::exists(index_path)) {
    if (options_.init_if_missing) {
      IndexBuilder::Options opts;
      opts.root_path = options_.root_path;
      IndexBuilder builder(opts);
      auto result = builder.BuildFull();
      if (!result.success) {
        std::cerr << "Failed to build index: " << result.error_message << "\n";
        return false;
      }
    } else {
      std::cerr << "Index not found and init_if_missing is false.\n";
      return false;
    }
  }

  // Verify the index can be loaded (v1: we reload per-request via
  // ExecuteAgentRequest, but we validate at startup).
  ArenaAllocator arena;
  StringPool pool(arena);
  SymbolIndex index(arena);
  if (!IndexSerializer::ReadIndex(index_path, arena, index, pool)) {
    std::cerr << "Failed to load index from " << index_path << "\n";
    return false;
  }

  return true;
}

bool ServiceRuntime::WriteServiceLock() {
  std::string lock_path =
      (fs::path(options_.root_path) / ".LOC" / "service" / "lock").string();
  std::ofstream f(lock_path);
  if (!f) return false;
#ifdef _WIN32
  f << GetCurrentProcessId();
#else
  f << getpid();
#endif
  return true;
}

bool ServiceRuntime::RemoveServiceLock() {
  std::string lock_path =
      (fs::path(options_.root_path) / ".LOC" / "service" / "lock").string();
  try {
    fs::remove(lock_path);
    return true;
  } catch (...) {
    return false;
  }
}

bool ServiceRuntime::WriteEndpoint(const std::string& endpoint) {
  std::string endpoint_path =
      (fs::path(options_.root_path) / ".LOC" / "service" / "endpoint.txt")
          .string();
  std::ofstream f(endpoint_path);
  if (!f) return false;
  f << endpoint;
  return true;
}

void ServiceRuntime::HandleRequest(const std::string& request_json) {
  std::string command = ExtractJsonStringValue(request_json, "command");
  if (command.empty()) {
    std::cout << "{\"type\":\"error\",\"code\":\"invalid_request\","
                 "\"message\":\"Missing command\"}\n";
    return;
  }

  AgentRequest req;
  if (command == "query")
    req.command = AgentCommand::query;
  else if (command == "ls")
    req.command = AgentCommand::ls;
  else if (command == "tree")
    req.command = AgentCommand::tree;
  else if (command == "check")
    req.command = AgentCommand::check;
  else if (command == "complete")
    req.command = AgentCommand::complete;
  else if (command == "help")
    req.command = AgentCommand::help;
  else if (command == "quit")
    req.command = AgentCommand::quit;
  else if (command == "outline")
    req.command = AgentCommand::outline;
  else if (command == "read")
    req.command = AgentCommand::read;
  else if (command == "scope")
    req.command = AgentCommand::scope;
  else if (command == "index")
    req.command = AgentCommand::index;
  else {
    std::cout << "{\"type\":\"error\",\"code\":\"invalid_request\","
                 "\"message\":\"Unknown command\"}\n";
    return;
  }

  std::string payload = ExtractJsonPayload(request_json);
  const std::string& search_json = payload.empty() ? request_json : payload;

  req.args = ExtractJsonStringArray(request_json, "args");
  if (req.args.empty() && req.command == AgentCommand::query) {
    req.args = ExtractJsonStringArray(search_json, "symbols");
  }
  req.json = ExtractJsonBoolValue(request_json, "json");
  if (!req.json && !payload.empty()) {
    req.json = ExtractJsonBoolValue(search_json, "json");
  }

  std::string root = ExtractJsonStringValue(request_json, "root");
  if (!root.empty()) {
    req.root = root;
  } else {
    req.root = options_.root_path;
  }

  req.limit = ExtractJsonUint32Value(request_json, "limit");
  req.depth = ExtractJsonUint32Value(request_json, "depth");

  std::string pattern = ExtractJsonStringValue(request_json, "pattern");
  if (!pattern.empty()) req.pattern = pattern;

  req.dirs_only = ExtractJsonBoolValue(request_json, "dirs_only");
  req.files_only = ExtractJsonBoolValue(request_json, "files_only");
  req.flat = ExtractJsonBoolValue(request_json, "flat");
  req.symbols = ExtractJsonBoolValue(request_json, "symbols");
  req.signatures = ExtractJsonBoolValue(request_json, "signatures");
  req.full = ExtractJsonBoolValue(request_json, "full");
  req.incremental = ExtractJsonBoolValue(request_json, "incremental");
  req.index_age = ExtractJsonBoolValue(request_json, "index_age");
  req.stats = ExtractJsonBoolValue(request_json, "stats");
  req.service_status = ExtractJsonBoolValue(request_json, "service_status");

  std::string readiness = ExtractJsonStringValue(request_json, "readiness");
  if (readiness == "build_if_missing")
    req.readiness_policy = ReadinessPolicy::build_if_missing;
  else if (readiness == "wait_for_ready")
    req.readiness_policy = ReadinessPolicy::wait_for_ready;
  else if (readiness == "repair_if_needed")
    req.readiness_policy = ReadinessPolicy::repair_if_needed;
  else if (readiness == "require_ready")
    req.readiness_policy = ReadinessPolicy::require_ready;

  std::string verify = ExtractJsonStringValue(request_json, "verify");
  if (verify == "none")
    req.verification_policy = VerificationPolicy::none;
  else if (verify == "stat")
    req.verification_policy = VerificationPolicy::stat;
  else if (verify == "file")
    req.verification_policy = VerificationPolicy::file;

  // Query options
  std::string kind = ExtractJsonStringValue(request_json, "kind");
  bool case_sensitive = ExtractJsonBoolValue(request_json, "case_sensitive");
  bool dedupe_surrounding =
      ExtractJsonBoolValue(request_json, "dedupe_surrounding");
  auto max_files_per_symbol =
      ExtractJsonUint32Value(request_json, "max_files_per_symbol");
  auto max_positions_per_file =
      ExtractJsonUint32Value(request_json, "max_positions_per_file");
  auto context_before = ExtractJsonUint32Value(request_json, "context_before");
  auto context_after = ExtractJsonUint32Value(request_json, "context_after");
  std::string surrounding_code =
      ExtractJsonStringValue(request_json, "surrounding_code");

  if (!kind.empty() || case_sensitive || dedupe_surrounding ||
      max_files_per_symbol.has_value() || max_positions_per_file.has_value() ||
      context_before.has_value() || context_after.has_value() ||
      !surrounding_code.empty()) {
    req.query_options = AgentQueryOptions();
    req.query_options->kind = kind.empty() ? std::nullopt : std::optional(kind);
    req.query_options->case_sensitive = case_sensitive;
    req.query_options->dedupe_surrounding = dedupe_surrounding;
    req.query_options->max_files_per_symbol = max_files_per_symbol;
    req.query_options->max_positions_per_file = max_positions_per_file;
    req.query_options->context_before = context_before;
    req.query_options->context_after = context_after;
    req.query_options->surrounding_code =
        surrounding_code.empty() ? std::nullopt : std::optional(surrounding_code);
  }

  // Read options
  auto lines_start = ExtractJsonUint32Value(request_json, "lines_start");
  auto lines_end = ExtractJsonUint32Value(request_json, "lines_end");
  auto bytes_start = ExtractJsonUint64Value(request_json, "bytes_start");
  auto bytes_end = ExtractJsonUint64Value(request_json, "bytes_end");

  if (lines_start.has_value() || lines_end.has_value() ||
      bytes_start.has_value() || bytes_end.has_value()) {
    req.read_options = AgentReadOptions();
    req.read_options->lines_start = lines_start;
    req.read_options->lines_end = lines_end;
    req.read_options->bytes_start = bytes_start;
    req.read_options->bytes_end = bytes_end;
  }

  // max_tokens / max_bytes go to the struct matching the command
  auto max_tokens = ExtractJsonUint32Value(request_json, "max_tokens");
  auto max_bytes = ExtractJsonUint32Value(request_json, "max_bytes");
  if (max_tokens.has_value() || max_bytes.has_value()) {
    if (req.command == AgentCommand::query) {
      if (!req.query_options.has_value()) req.query_options = AgentQueryOptions();
      req.query_options->max_tokens = max_tokens;
      req.query_options->max_bytes = max_bytes;
    } else {
      if (!req.read_options.has_value()) req.read_options = AgentReadOptions();
      req.read_options->max_tokens = max_tokens;
      req.read_options->max_bytes = max_bytes;
    }
  }

  std::string complete_kind =
      ExtractJsonStringValue(request_json, "complete_kind");
  if (!complete_kind.empty()) req.complete_kind = complete_kind;

  ExecuteAgentRequest(req);
}

void ServiceRuntime::Run() {
  options_.root_path = ToAbsolutePath(options_.root_path);

  std::string endpoint =
      options_.endpoint.empty()
          ? DefaultEndpointForRoot(options_.root_path)
          : options_.endpoint;

  std::string service_dir =
      (fs::path(options_.root_path) / ".LOC" / "service").string();
  try {
    fs::create_directories(service_dir);
  } catch (...) {
    std::cerr << "Failed to create service directory.\n";
    return;
  }

  if (!LoadOrBuildIndex()) {
    return;
  }

  if (!WriteEndpoint(endpoint)) {
    std::cerr << "Failed to write endpoint file.\n";
    return;
  }

  if (!WriteServiceLock()) {
    std::cerr << "Failed to write service lock.\n";
    return;
  }

  auto server = CreateIpcServer();
  server_ = server.get();
  if (!server->Start(endpoint)) {
    std::cerr << "Failed to start IPC server.\n";
    RemoveServiceLock();
    return;
  }

  std::unique_ptr<FileWatcher> watcher;
  if (options_.watch) {
    FileWatcher::Options wopts;
    wopts.root_path = options_.root_path;
    wopts.settle_ms = 200;
    wopts.on_changes = [this](std::vector<std::string> changed) {
      (void)changed;
      IndexBuilder::Options opts;
      opts.root_path = options_.root_path;
      IndexBuilder builder(opts);
      auto result = builder.BuildFull();
      if (!result.success) {
        std::cerr << "Watcher rebuild failed: " << result.error_message << "\n";
      }
    };

    watcher = std::make_unique<FileWatcher>(wopts);
    watcher_ = watcher.get();
    if (!watcher->Start()) {
      std::cerr << "Failed to start file watcher.\n";
    }
  }

  running_ = true;

  while (!stop_requested_) {
    std::unique_ptr<IpcConnection> conn(server->AcceptConnection());
    if (!conn) break;
    if (stop_requested_) break;

    std::string request_line;
    if (conn->ReceiveLine(request_line)) {
      if (request_line.find("\"command\":\"quit\"") != std::string::npos ||
          request_line.find("\"command\":\"stop\"") != std::string::npos) {
        conn->Send(
            "{\"type\":\"end\",\"request_id\":\"quit\","
            "\"message\":\"shutting down\"}\n");
        Stop();
        break;
      }

      std::streambuf* old_cout = std::cout.rdbuf();
      std::ostringstream oss;
      std::cout.rdbuf(oss.rdbuf());

      HandleRequest(request_line);

      std::cout.rdbuf(old_cout);
      std::string response = oss.str();

      conn->Send(response);
      if (!response.empty() && response.back() != '\n') {
        conn->Send("\n");
      }
    }
  }

  if (watcher_) {
    watcher_->Stop();
    watcher_ = nullptr;
  }

  running_ = false;
  RemoveServiceLock();
  server->Stop();
}

void ServiceRuntime::Stop() {
  stop_requested_ = true;
  if (server_) {
    server_->Stop();
  }
  if (watcher_) {
    watcher_->Stop();
  }
}

bool ServiceRuntime::IsRunning() const { return running_; }

// -------------------------------------------------------------------
// Standalone helpers
// -------------------------------------------------------------------

bool IsServiceRunning(const std::string& root_path) {
  std::string abs_root;
  try {
    abs_root = fs::absolute(root_path).string();
  } catch (...) {
    abs_root = root_path;
  }

  std::string lock_path =
      (fs::path(abs_root) / ".LOC" / "service" / "lock").string();
  if (!fs::exists(lock_path)) return false;

  std::ifstream f(lock_path);
  if (!f) return false;
  std::string pid_str;
  std::getline(f, pid_str);
  if (pid_str.empty()) return false;

#ifdef _WIN32
  DWORD pid = static_cast<DWORD>(std::strtoul(pid_str.c_str(), nullptr, 10));
  HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
  if (hProcess == nullptr) return false;
  DWORD exit_code = 0;
  bool running =
      GetExitCodeProcess(hProcess, &exit_code) && exit_code == STILL_ACTIVE;
  CloseHandle(hProcess);
  return running;
#else
  // Linux stub: assume running if lock exists.
  return true;
#endif
}

std::string GetServiceEndpoint(const std::string& root_path) {
  std::string abs_root;
  try {
    abs_root = fs::absolute(root_path).string();
  } catch (...) {
    abs_root = root_path;
  }

  std::string endpoint_path =
      (fs::path(abs_root) / ".LOC" / "service" / "endpoint.txt").string();
  std::ifstream f(endpoint_path);
  if (!f) return {};
  std::string endpoint;
  std::getline(f, endpoint);
  return endpoint;
}

}  // namespace loc
