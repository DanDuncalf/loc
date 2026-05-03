#include "loc_service.h"

#include "loc_agent.h"
#include "loc_builder.h"
#include "loc_ipc.h"
#include "loc_json.h"
#include "loc_persist.h"
#include "loc_schema.h"
#include "loc_watcher.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>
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
// Files table reader (duplicated here to avoid cross-file dependency)
// -------------------------------------------------------------------
bool LoadFilesTable(const std::string& path,
                    std::vector<FileEntry>& out_entries,
                    std::string& out_strings) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;

  struct Header {
    uint32_t magic;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t reserved;
    uint64_t file_count;
    uint64_t reserved2;
  };
  static_assert(sizeof(Header) == 32, "Header size mismatch");

  Header header = {};
  file.read(reinterpret_cast<char*>(&header), sizeof(header));
  if (!file || header.magic != 0x46494C45) return false;

  out_entries.resize(header.file_count);
  if (header.file_count > 0) {
    file.read(reinterpret_cast<char*>(out_entries.data()),
              header.file_count * sizeof(FileEntry));
    if (!file) return false;
  }

  file.seekg(0, std::ios::end);
  size_t total = static_cast<size_t>(file.tellg());
  size_t strings_offset =
      sizeof(header) + static_cast<size_t>(header.file_count) * sizeof(FileEntry);
  if (total > strings_offset) {
    size_t strings_size = total - strings_offset;
    out_strings.resize(strings_size);
    file.seekg(static_cast<std::streamoff>(strings_offset), std::ios::beg);
    file.read(out_strings.data(), static_cast<std::streamsize>(strings_size));
    if (!file) return false;
  } else {
    out_strings.clear();
  }
  return true;
}

// -------------------------------------------------------------------
// JSON request helpers using the bounded JsonParser
// -------------------------------------------------------------------

static bool ExtractPayloadRaw(const std::string& json, std::string& out) {
  // Find the raw "payload" object substring by brace matching.
  size_t pos = json.find("\"payload\"");
  if (pos == std::string::npos) return false;
  pos = json.find(':', pos);
  if (pos == std::string::npos) return false;
  ++pos;
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' ||
                               json[pos] == '\n' || json[pos] == '\r')) {
    ++pos;
  }
  if (pos >= json.size() || json[pos] != '{') return false;
  size_t start = pos;
  size_t depth = 1;
  ++pos;
  while (pos < json.size() && depth > 0) {
    char c = json[pos];
    if (c == '"') {
      ++pos;
      while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) ++pos;
        ++pos;
      }
      if (pos < json.size()) ++pos;
    } else {
      if (c == '{') ++depth;
      else if (c == '}') --depth;
      ++pos;
    }
  }
  out = json.substr(start, pos - start);
  return true;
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

  if (!LoadSnapshot()) {
    std::cerr << "Failed to load initial index snapshot.\n";
    return false;
  }

  return true;
}

bool ServiceRuntime::LoadSnapshot() {
  std::string loc_dir = (fs::path(options_.root_path) / ".LOC").string();
  std::string index_path = (fs::path(loc_dir) / kIndexFileName).string();

  auto snapshot = std::make_shared<LoadedIndex>();
  if (IndexSerializer::ReadIndex(index_path, snapshot->arena, snapshot->index,
                                  snapshot->pool) != LoadStatus::kOk) {
    return false;
  }

  std::string files_path = (fs::path(loc_dir) / kFilesFileName).string();
  LoadFilesTable(files_path, snapshot->file_entries, snapshot->file_strings);

  // Build string-to-id lookup for thread-safe querying without Intern().
  for (auto it = snapshot->index.begin(); it != snapshot->index.end(); ++it) {
    const SymbolEntry* entry = snapshot->index.GetSymbolEntry(*it);
    if (!entry) continue;
    std::string_view sv = snapshot->pool.Resolve(entry->string_id);
    snapshot->string_id_by_text[std::string(sv)] = entry->string_id;
  }

  PublishSnapshot(std::move(snapshot));
  return true;
}

void ServiceRuntime::PublishSnapshot(
    std::shared_ptr<const LoadedIndex> snapshot) {
  std::lock_guard<std::mutex> lock(snapshot_mutex_);
  active_snapshot_ = std::move(snapshot);
}

std::shared_ptr<const LoadedIndex> ServiceRuntime::GetSnapshot() const {
  std::lock_guard<std::mutex> lock(snapshot_mutex_);
  return active_snapshot_;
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

int ServiceRuntime::HandleRequest(const std::string& request_json,
                                  std::ostream& out) {
  if (request_json.size() > JsonParser::kMaxInputSize) {
    out << "{\"type\":\"error\",\"code\":\"request_too_large\","
           "\"message\":\"Request exceeds maximum size\"}\n";
    return 1;
  }

  JsonNode doc;
  JsonParseStatus status = JsonParser::Parse(request_json, doc);
  if (status != JsonParseStatus::kOk || !doc.IsObject()) {
    out << "{\"type\":\"error\",\"code\":\"invalid_request\","
           "\"message\":\"Malformed JSON request\"}\n";
    return 1;
  }

  const JsonNode* cmd_node = doc.Get("command");
  if (!cmd_node || !cmd_node->IsString()) {
    out << "{\"type\":\"error\",\"code\":\"invalid_request\","
           "\"message\":\"Missing command\"}\n";
    return 1;
  }
  std::string command = cmd_node->string_value;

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
    out << "{\"type\":\"error\",\"code\":\"invalid_request\","
           "\"message\":\"Unknown command\"}\n";
    return 1;
  }

  // Extract payload as raw substring for legacy symbol lookup fallback.
  std::string payload_raw;
  ExtractPayloadRaw(request_json, payload_raw);

  const JsonNode* payload_node = doc.Get("payload");

  // Helper: look in payload first, then top-level doc.
  auto find_node = [&](const char* key) -> const JsonNode* {
    const JsonNode* n = payload_node && payload_node->IsObject()
                            ? payload_node->Get(key)
                            : nullptr;
    if (n) return n;
    return doc.Get(key);
  };

  // terms array (strict CLI field)
  const JsonNode* terms_node = find_node("terms");
  if (terms_node && terms_node->IsArray()) {
    for (const auto& el : terms_node->array_elements) {
      if (el.IsString()) req.terms.push_back(el.string_value);
    }
  }
  // symbols array (legacy wire-protocol field, mapped to terms)
  if (req.terms.empty() && req.command == AgentCommand::query) {
    const JsonNode* symbols_node = find_node("symbols");
    if (symbols_node && symbols_node->IsArray()) {
      for (const auto& el : symbols_node->array_elements) {
        if (el.IsString()) req.terms.push_back(el.string_value);
      }
    }
  }

  const JsonNode* file_node = find_node("file");
  if (file_node && file_node->IsString()) req.file = file_node->string_value;

  const JsonNode* scope_id_node = find_node("scope_id");
  if (scope_id_node && scope_id_node->IsString()) req.scope_id = scope_id_node->string_value;

  const JsonNode* partial_node = find_node("partial");
  if (partial_node && partial_node->IsString()) req.partial = partial_node->string_value;

  const JsonNode* path_node = find_node("path");
  if (path_node && path_node->IsString()) req.path = path_node->string_value;

  req.json = false;
  const JsonNode* json_node = find_node("json");
  if (json_node) {
    if (json_node->IsBool()) req.json = json_node->bool_value;
    else if (json_node->IsNumber()) req.json = json_node->AsUint32() != 0;
  }

  const JsonNode* root_node = find_node("root");
  if (root_node && root_node->IsString()) {
    req.root = root_node->string_value;
  } else {
    req.root = options_.root_path;
  }

  const JsonNode* limit_node = find_node("limit");
  if (limit_node && limit_node->IsNumber()) req.limit = limit_node->AsUint32();

  const JsonNode* depth_node = find_node("depth");
  if (depth_node && depth_node->IsNumber()) req.depth = depth_node->AsUint32();

  const JsonNode* pattern_node = find_node("pattern");
  if (pattern_node && pattern_node->IsString()) req.pattern = pattern_node->string_value;

  auto get_bool = [&](const char* key) -> bool {
    const JsonNode* n = find_node(key);
    if (!n) return false;
    if (n->IsBool()) return n->bool_value;
    if (n->IsNumber()) return n->AsUint32() != 0;
    return false;
  };

  req.dirs_only = get_bool("dirs_only");
  req.files_only = get_bool("files_only");
  req.flat = get_bool("flat");
  req.symbols = get_bool("symbols");
  req.signatures = get_bool("signatures");
  req.full = get_bool("full");
  req.incremental = get_bool("incremental");
  req.index_age = get_bool("index_age");
  req.stats = get_bool("stats");
  req.service_status = get_bool("service_status");

  const JsonNode* readiness_node = find_node("readiness");
  if (readiness_node && readiness_node->IsString()) {
    std::string r = readiness_node->string_value;
    if (r == "build_if_missing")
      req.readiness_policy = ReadinessPolicy::build_if_missing;
    else if (r == "wait_for_ready")
      req.readiness_policy = ReadinessPolicy::wait_for_ready;
    else if (r == "repair_if_needed")
      req.readiness_policy = ReadinessPolicy::repair_if_needed;
    else if (r == "require_ready")
      req.readiness_policy = ReadinessPolicy::require_ready;
  }

  const JsonNode* verify_node = find_node("verify");
  if (verify_node && verify_node->IsString()) {
    std::string v = verify_node->string_value;
    if (v == "none")
      req.verification_policy = VerificationPolicy::none;
    else if (v == "stat")
      req.verification_policy = VerificationPolicy::stat;
    else if (v == "file")
      req.verification_policy = VerificationPolicy::file;
  }

  // Query/read options: check payload first, then top level.
  auto get_opt_string = [&](const char* key) -> std::optional<std::string> {
    const JsonNode* n = find_node(key);
    if (n && n->IsString()) return n->string_value;
    return std::nullopt;
  };
  auto get_opt_uint32 = [&](const char* key) -> std::optional<uint32_t> {
    const JsonNode* n = find_node(key);
    if (n && n->IsNumber()) return n->AsUint32();
    return std::nullopt;
  };
  auto get_opt_uint64 = [&](const char* key) -> std::optional<uint64_t> {
    const JsonNode* n = find_node(key);
    if (n && n->IsNumber()) return n->AsUint64();
    return std::nullopt;
  };

  std::string kind = get_opt_string("kind").value_or("");
  bool case_sensitive = false;
  const JsonNode* cs_node = find_node("case_sensitive");
  if (cs_node) {
    if (cs_node->IsBool()) case_sensitive = cs_node->bool_value;
    else if (cs_node->IsNumber()) case_sensitive = cs_node->AsUint32() != 0;
  }
  bool dedupe_surrounding = false;
  const JsonNode* ds_node = find_node("dedupe_surrounding");
  if (ds_node) {
    if (ds_node->IsBool()) dedupe_surrounding = ds_node->bool_value;
    else if (ds_node->IsNumber()) dedupe_surrounding = ds_node->AsUint32() != 0;
  }
  auto max_files_per_symbol = get_opt_uint32("max_files_per_symbol");
  auto max_positions_per_file = get_opt_uint32("max_positions_per_file");
  auto context_before = get_opt_uint32("context_before");
  auto context_after = get_opt_uint32("context_after");
  std::string surrounding_code = get_opt_string("surrounding_code").value_or("");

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
  auto lines_start = get_opt_uint32("lines_start");
  auto lines_end = get_opt_uint32("lines_end");
  auto bytes_start = get_opt_uint64("bytes_start");
  auto bytes_end = get_opt_uint64("bytes_end");

  if (lines_start.has_value() || lines_end.has_value() ||
      bytes_start.has_value() || bytes_end.has_value()) {
    req.read_options = AgentReadOptions();
    req.read_options->lines_start = lines_start;
    req.read_options->lines_end = lines_end;
    req.read_options->bytes_start = bytes_start;
    req.read_options->bytes_end = bytes_end;
  }

  // max_tokens / max_bytes
  auto max_tokens = get_opt_uint32("max_tokens");
  auto max_bytes = get_opt_uint32("max_bytes");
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

  std::string complete_kind = get_opt_string("complete_kind").value_or("");
  if (!complete_kind.empty()) req.complete_kind = complete_kind;

  return ExecuteAgentRequest(req, out);
}

void ServiceRuntime::ProcessConnection(std::unique_ptr<IpcConnection> conn,
                                       const std::string& request_line) {
  std::ostringstream oss;
  int exit_code = 0;
  try {
    exit_code = HandleRequest(request_line, oss);
  } catch (const std::exception& e) {
    oss << "{\"type\":\"error\",\"code\":\"internal_error\","
           "\"message\":\""
        << e.what() << "\"}\n";
    exit_code = 1;
  }

  std::string response = oss.str();
  conn->Send(response);
  if (!response.empty() && response.back() != '\n') {
    conn->Send("\n");
  }

  // Emit a trailer with the exit code so the CLI caller can mirror it.
  std::ostringstream trailer;
  trailer << "{\"type\":\"_service_exit\",\"code\":" << exit_code << "}\n";
  conn->Send(trailer.str());
}

void ServiceRuntime::WorkerLoop() {
  while (!stop_requested_) {
    std::unique_lock<std::mutex> lock(queue_mutex_);
    queue_cv_.wait(lock, [this]() {
      return !work_queue_.empty() || stop_requested_;
    });
    if (stop_requested_) break;

    auto item = std::move(work_queue_.front());
    work_queue_.pop();
    lock.unlock();

    ProcessConnection(std::move(item.connection), item.request_line);
  }
}

void ServiceRuntime::RebuildLoop() {
  while (!stop_requested_) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    if (stop_requested_) break;
    if (!rebuild_requested_.exchange(false)) continue;

    IndexBuilder::Options opts;
    opts.root_path = options_.root_path;
    IndexBuilder builder(opts);
    auto result = builder.BuildFull();
    if (!result.success) {
      std::cerr << "Watcher rebuild failed: " << result.error_message << "\n";
      continue;
    }

    if (!LoadSnapshot()) {
      std::cerr << "Failed to reload index after rebuild.\n";
      continue;
    }
  }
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

  // Start worker threads.
  int thread_count = options_.threads > 1 ? options_.threads : 1;
  for (int i = 0; i < thread_count; ++i) {
    workers_.emplace_back([this]() { WorkerLoop(); });
  }

  // Start file watcher if requested.
  std::unique_ptr<FileWatcher> watcher;
  if (options_.watch) {
    FileWatcher::Options wopts;
    wopts.root_path = options_.root_path;
    wopts.settle_ms = 200;
    wopts.on_changes = [this](std::vector<std::string> changed) {
      (void)changed;
      rebuild_requested_.store(true);
    };

    watcher = std::make_unique<FileWatcher>(wopts);
    watcher_ = watcher.get();
    if (!watcher->Start()) {
      std::cerr << "Failed to start file watcher.\n";
    }
  }

  // Start background rebuild thread.
  rebuild_thread_ = std::thread([this]() { RebuildLoop(); });

  running_ = true;

  // Main accept loop.
  while (!stop_requested_) {
    std::unique_ptr<IpcConnection> conn(server->AcceptConnection());
    if (!conn) {
      if (stop_requested_) break;
      continue;
    }
    if (stop_requested_) break;

    std::string request_line;
    if (!conn->ReceiveLine(request_line)) {
      continue;
    }

    if (request_line.find("\"command\":\"quit\"") != std::string::npos ||
        request_line.find("\"command\":\"stop\"") != std::string::npos) {
      conn->Send(
          "{\"type\":\"end\",\"request_id\":\"quit\","
          "\"message\":\"shutting down\"}\n");
      Stop();
      break;
    }

    std::lock_guard<std::mutex> lock(queue_mutex_);
    if (work_queue_.size() >= kMaxQueueDepth) {
      conn->Send(
          "{\"type\":\"error\",\"code\":\"service_busy\","
          "\"message\":\"Worker pool exhausted, request rejected\"}\n");
      continue;
    }
    work_queue_.push({std::move(conn), std::move(request_line)});
    queue_cv_.notify_one();
  }

  // Graceful shutdown.
  stop_requested_ = true;
  queue_cv_.notify_all();

  for (auto& t : workers_) {
    if (t.joinable()) {
      t.join();
    }
  }

  if (rebuild_thread_.joinable()) {
    rebuild_thread_.join();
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
  queue_cv_.notify_all();
}

bool ServiceRuntime::IsRunning() const { return running_; }

// -------------------------------------------------------------------
// Standalone helpers
// -------------------------------------------------------------------

const char* ServiceStatusToString(ServiceStatus status) {
  switch (status) {
    case ServiceStatus::kNotRunning: return "not_running";
    case ServiceStatus::kRunning: return "running";
    case ServiceStatus::kStaleLock: return "stale_lock";
    case ServiceStatus::kVersionMismatch: return "version_mismatch";
    case ServiceStatus::kUnresponsive: return "unresponsive";
  }
  return "unknown";
}

ServiceStatusResult CheckServiceStatus(const std::string& root_path) {
  ServiceStatusResult result;
  std::string abs_root;
  try {
    abs_root = fs::absolute(root_path).string();
  } catch (...) {
    abs_root = root_path;
  }
  result.endpoint = GetServiceEndpoint(abs_root);

  std::string lock_path =
      (fs::path(abs_root) / ".LOC" / "service" / "lock").string();
  if (!fs::exists(lock_path)) {
    result.status = ServiceStatus::kNotRunning;
    return result;
  }

  std::ifstream f(lock_path);
  if (!f) {
    result.status = ServiceStatus::kNotRunning;
    return result;
  }

  std::string pid_str;
  std::getline(f, pid_str);
  if (pid_str.empty()) {
    result.status = ServiceStatus::kStaleLock;
    try {
      fs::remove(lock_path);
    } catch (...) {
    }
    return result;
  }

#ifdef _WIN32
  DWORD pid = static_cast<DWORD>(std::strtoul(pid_str.c_str(), nullptr, 10));
  HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
  if (hProcess == nullptr) {
    result.status = ServiceStatus::kStaleLock;
    try {
      fs::remove(lock_path);
    } catch (...) {
    }
    return result;
  }
  DWORD exit_code = 0;
  bool process_running =
      GetExitCodeProcess(hProcess, &exit_code) && exit_code == STILL_ACTIVE;
  CloseHandle(hProcess);
  if (!process_running) {
    result.status = ServiceStatus::kStaleLock;
    try {
      fs::remove(lock_path);
    } catch (...) {
    }
    return result;
  }
#else
  pid_t pid = static_cast<pid_t>(std::strtol(pid_str.c_str(), nullptr, 10));
  if (kill(pid, 0) != 0) {
    result.status = ServiceStatus::kStaleLock;
    try {
      fs::remove(lock_path);
    } catch (...) {
    }
    return result;
  }
#endif

  // Process exists; verify endpoint responsiveness.
  if (result.endpoint.empty()) {
    result.status = ServiceStatus::kUnresponsive;
    return result;
  }

  auto client = CreateIpcClient();
  if (!client->Connect(result.endpoint)) {
    result.status = ServiceStatus::kUnresponsive;
    return result;
  }

  std::string ping =
      "{\"version\":\"1\",\"request_id\":\"ping\",\"command\":"
      "\"check\",\"payload\":{\"service_status\":true,\"json\":true}}";
  if (!client->Send(ping + "\n")) {
    result.status = ServiceStatus::kUnresponsive;
    return result;
  }

  std::string response;
  if (!client->ReceiveLine(response)) {
    result.status = ServiceStatus::kUnresponsive;
    return result;
  }

  if (response.find("\"type\":\"error\"") != std::string::npos &&
      response.find("version") != std::string::npos) {
    result.status = ServiceStatus::kVersionMismatch;
    result.error_message = "Protocol version mismatch";
    return result;
  }

  if (response.find("\"type\":\"check\"") != std::string::npos ||
      response.find("\"type\":\"begin\"") != std::string::npos ||
      response.find("\"index_state\"") != std::string::npos) {
    result.status = ServiceStatus::kRunning;
    return result;
  }

  result.status = ServiceStatus::kUnresponsive;
  return result;
}

bool IsServiceRunning(const std::string& root_path) {
  auto result = CheckServiceStatus(root_path);
  return result.status == ServiceStatus::kRunning;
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
