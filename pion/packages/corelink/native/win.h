#define LIBARCHIVE_STATIC
#include <archive.h>
#include <archive_entry.h>
#include <initguid.h>
#include <cor.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
static string utf8(const wchar_t *s) { return fs::path(s).u8string(); }
static json unpack(fs::path src, fs::path dest) {
  require(clean(dest) && !fs::exists(dest), "暂存目录异常");
  fs::create_directories(dest);
  unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
  auto a = reader.get();
  archive_read_support_format_zip(a);
  archive_read_support_format_7zip(a);
  require(archive_read_open_filename_w(a, src.c_str(), 65536) == ARCHIVE_OK, "无法打开 ZIP 或 7z");
  archive_entry *e;
  int rc, files = 0;
  int64_t total = 0;
  while ((rc = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
    if (archive_entry_filetype(e) == AE_IFDIR)
      continue;
    auto w = archive_entry_pathname_w(e);
    require(w && archive_entry_filetype(e) == AE_IFREG && !archive_entry_hardlink(e) &&
                !archive_entry_symlink(e),
            "不支持链接或特殊文件");
    auto name = fs::path(w).generic_u8string();
    require(relative_ok(name) && ++files <= 50000, "压缩包路径或数量异常");
    auto target = dest / fs::u8path(name);
    require(clean(target) && !fs::exists(target), "文件路径冲突");
    fs::create_directories(target.parent_path());
    ofstream f(target, ios::binary);
    f.exceptions(ios::badbit | ios::failbit);
    char buf[65536];
    la_ssize_t n;
    while ((n = archive_read_data(a, buf, sizeof buf)) > 0) {
      total += n;
      require(total <= 4LL * 1024 * 1024 * 1024, "解压内容大于 4 GiB");
      f.write(buf, n);
    }
    require(n == 0, "压缩包已损坏");
    f.close();
  }
  require(rc == ARCHIVE_EOF && files > 0, "压缩包无效或为空");
  return files;
}
// Read the CLR metadata tables without loading or executing the plugin.
static json clr(fs::path path) {
  using Factory = HRESULT(STDAPICALLTYPE *)(REFCLSID, REFIID, void **);
  static auto factory = (Factory)GetProcAddress(
      LoadLibraryExW(L"mscoree.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), "MetaDataGetDispenser");
  require(factory != nullptr, ".NET 元数据接口不可用");
  const GUID dispenser = {0xe5cb7a31, 0x7512, 0x11d2, {0x89, 0xce, 0x00, 0x80, 0xc7, 0x92, 0xe5, 0xd8}};
  ComPtr<IMetaDataDispenser> d;
  require(SUCCEEDED(factory(dispenser, IID_IMetaDataDispenser, (void **)d.GetAddressOf())),
          "无法读取 CLR 元数据");
  ComPtr<IMetaDataImport> imp;
  if (FAILED(d->OpenScope(path.c_str(), ofRead | ofCopyMemory, IID_IMetaDataImport,
                          (IUnknown **)imp.GetAddressOf())))
    return nullptr;
  ComPtr<IMetaDataAssemblyImport> asmimp;
  if (FAILED(imp->QueryInterface(IID_IMetaDataAssemblyImport, (void **)asmimp.GetAddressOf())))
    return nullptr;
  mdAssembly assembly;
  wchar_t name[1024] = {};
  ULONG count = 0;
  json refs = json::array(), ids = json::array(), deps = json::array();
  if (SUCCEEDED(asmimp->GetAssemblyFromScope(&assembly)) &&
      asmimp->GetAssemblyProps(assembly, nullptr, nullptr, nullptr, name, 1024, &count, nullptr, nullptr) ==
          S_OK)
    ids.push_back(utf8(name));
  HCORENUM it = nullptr;
  mdAssemblyRef token;
  while (asmimp->EnumAssemblyRefs(&it, &token, 1, &count) == S_OK && count) {
    ASSEMBLYMETADATA md = {};
    if (asmimp->GetAssemblyRefProps(token, nullptr, nullptr, name, 1024, &count, &md, nullptr, nullptr,
                                    nullptr) == S_OK) {
      auto ver = to_string(md.usMajorVersion) + "." + to_string(md.usMinorVersion) + "." +
                 to_string(md.usBuildNumber);
      refs.push_back({{"name", utf8(name)}, {"version", ver}});
    }
  }
  if (it)
    asmimp->CloseEnum(it);
  it = nullptr;
  mdCustomAttribute attr;
  while (imp->EnumCustomAttributes(&it, 0, 0, &attr, 1, &count) == S_OK && count) {
    mdToken type, owner;
    const void *data;
    ULONG size;
    if (FAILED(imp->GetCustomAttributeProps(attr, nullptr, &type, &data, &size)) || size < 4 ||
        TypeFromToken(type) != mdtMemberRef)
      continue;
    if (FAILED(imp->GetMemberRefProps(type, &owner, nullptr, 0, nullptr, nullptr, nullptr)) ||
        TypeFromToken(owner) != mdtTypeRef)
      continue;
    if (imp->GetTypeRefProps(owner, nullptr, name, 1024, &count) != S_OK)
      continue;
    wstring key = name;
    if (key != L"BepInEx.BepInPlugin" && key != L"BepInEx.BepInDependency")
      continue;
    auto p = (const unsigned char *)data;
    if (p[0] != 1 || p[1] != 0 || p[2] >= 0xc0)
      continue;
    unsigned offset = p[2] < 128 ? 3 : 4;
    unsigned len = offset == 3 ? p[2] : ((p[2] & 63) * 256 + p[3]);
    if (offset + len <= size)
      (key == L"BepInEx.BepInPlugin" ? ids : deps).push_back(string((const char *)p + offset, len));
  }
  if (it)
    imp->CloseEnum(it);
  return {{"refs", refs}, {"ids", ids}, {"deps", deps}};
}
// WinHTTP and process handles are restricted to this adapter.
struct Web {
  HINTERNET h;
  Web(HINTERNET v) : h(v) { require(h != nullptr, "建立连接失败"); }
  ~Web() { WinHttpCloseHandle(h); }
};
static json fetch(string url, string body, bool download) {
  auto u = fs::u8path(url).wstring();
  URL_COMPONENTS parts = {};
  parts.dwStructSize = sizeof parts;
  parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = (DWORD)-1;
  require(WinHttpCrackUrl(u.data(), u.size(), 0, &parts) && parts.nScheme == INTERNET_SCHEME_HTTPS,
          "需要 HTTPS 地址");
  wstring host(parts.lpszHostName, parts.dwHostNameLength), path(parts.lpszUrlPath, parts.dwUrlPathLength);
  if (parts.dwExtraInfoLength)
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
  bool local = host == L"127.0.0.1" && !download;
  require(local || host == L"github.com" || host == L"api.github.com", "不支持的下载来源");
  Web session(WinHttpOpen(L"Bunker/0.4",
                          local ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                          nullptr, nullptr, 0));
  WinHttpSetTimeouts(session.h, 5000, 7000, 15000, 20000);
  Web conn(WinHttpConnect(session.h, host.c_str(), parts.nPort, 0));
  bool put = local && !body.empty();
  Web req(WinHttpOpenRequest(conn.h, put ? L"PUT" : L"GET", path.c_str(), nullptr, nullptr, nullptr,
                             WINHTTP_FLAG_SECURE));
  DWORD policy =
      local ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
  require(WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy),
          "重定向设置失败");
  if (local) {
    DWORD flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_CN_INVALID |
                  SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE;
    WinHttpSetOption(req.h, WINHTTP_OPTION_SECURITY_FLAGS, &flags, sizeof flags);
  }
  string data;
  if (put) {
    uLongf len = compressBound(body.size());
    data.resize(len);
    require(compress((Bytef *)data.data(), &len, (Bytef *)body.data(), body.size()) == Z_OK, "压缩失败");
    data.resize(len);
  }
  require(WinHttpSendRequest(req.h, put ? L"Content-Type: application/json" : nullptr, put ? -1 : 0,
                             data.empty() ? nullptr : data.data(), data.size(), data.size(), 0) &&
              WinHttpReceiveResponse(req.h, nullptr),
          "服务端连接失败");
  DWORD code = 0, len = sizeof code;
  WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &len,
                      nullptr);
  if (local && code == 404)
    return nullptr;
  require(code >= 200 && code < 300, "HTTP " + to_string(code));
  string response;
  DWORD got = 0;
  char buf[65536];
  for (;;) {
    require(WinHttpReadData(req.h, buf, sizeof buf, &got), "读取响应失败");
    if (!got)
      break;
    require(response.size() + got <= (download ? 1024ull : 64ull) * 1024 * 1024, "响应过大");
    response.append(buf, got);
  }
  if (download) {
    auto p = fs::u8path(body);
    require(clean(p) && !fs::exists(p), "暂存文件冲突");
    write_atomic(p, response.data(), response.size());
    return true;
  }
  if (local && response.size() >= 2 && (response[0] & 15) == 8) {
    for (uLongf cap = 65536; cap <= 67108864; cap *= 2) {
      string plain(cap, 0);
      uLongf n = cap;
      int rc = uncompress((Bytef *)plain.data(), &n, (Bytef *)response.data(), response.size());
      if (rc == Z_OK) {
        plain.resize(n);
        response = std::move(plain);
        break;
      }
      if (rc != Z_BUF_ERROR)
        break;
    }
  }
  auto j = json::parse(response, nullptr, false);
  if (j.is_discarded())
    return response;
  if (j.is_object() && j.contains("errmsg") && j["errmsg"].dump().find("UNHANDLED") != string::npos)
    return nullptr;
  return j;
}
static bool listening(int port) {
  static WSADATA w;
  static int startup = WSAStartup(MAKEWORD(2, 2), &w);
  require(!startup, "网络接口不可用");
  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  require(s != INVALID_SOCKET, "创建套接字失败");
  u_long mode = 1;
  ioctlsocket(s, FIONBIO, &mode);
  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(port);
  bool ok = connect(s, (sockaddr *)&addr, sizeof addr) == 0;
  if (!ok && WSAGetLastError() == WSAEWOULDBLOCK) {
    fd_set write, err;
    FD_ZERO(&write);
    FD_SET(s, &write);
    err = write;
    timeval t = {0, 150000};
    ok = select(0, nullptr, &write, &err, &t) > 0 && FD_ISSET(s, &write);
  }
  closesocket(s);
  return ok;
}
struct Notifications {
  mutex mu;
  condition_variable cv;
  deque<json> events;
  bool closed = false;
  void post(json e) {
    lock_guard<mutex> lock(mu);
    if (closed)
      return;
    if (events.size() > 10000 && e.contains("line"))
      return;
    events.push_back(std::move(e));
    cv.notify_one();
  }
};
// Process watchers can outlive the window. Do not destroy shared state under a watcher.
static Notifications &bus = *new Notifications;
static map<DWORD, HANDLE> children;
static json spawn_child(string exe, json options) {
  auto path = fs::u8path(exe);
  require(clean(path) && fs::is_regular_file(path), "程序不存在");
  auto args = fs::u8path(options.value("args", "")).wstring();
  auto cmd = L"\"" + path.wstring() + L"\" " + args;
  bool capture = options.value("capture", false);
  STARTUPINFOW si = {};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi = {};
  HANDLE rd = nullptr, wr = nullptr;
  if (capture) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
    require(CreatePipe(&rd, &wr, &sa, 0), "创建日志管道失败");
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                               0, nullptr);
  }
  auto ok = CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, capture,
                           capture ? CREATE_NO_WINDOW : 0, nullptr, path.parent_path().c_str(), &si, &pi);
  if (capture) {
    CloseHandle(wr);
    CloseHandle(si.hStdInput);
  }
  if (!ok) {
    if (rd)
      CloseHandle(rd);
    throw runtime_error("启动进程失败");
  }
  CloseHandle(pi.hThread);
  DWORD pid = pi.dwProcessId;
  if (capture) {
    HANDLE own = nullptr;
    DuplicateHandle(GetCurrentProcess(), pi.hProcess, GetCurrentProcess(), &own, 0, FALSE,
                    DUPLICATE_SAME_ACCESS);
    children[pid] = own;
    thread([rd, pid]() {
      char buf[4096];
      DWORD n;
      string line;
      while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n)
        for (DWORD i = 0; i < n; ++i) {
          if (buf[i] == '\n' || line.size() >= 65535) {
            bus.post({{"pid", pid}, {"line", line}});
            line.clear();
          } else if (buf[i] != '\r')
            line += buf[i];
        }
      if (!line.empty())
        bus.post({{"pid", pid}, {"line", line}});
      CloseHandle(rd);
    }).detach();
  }
  auto proc = pi.hProcess;
  int port = options.value("port", 0);
  thread([pid, proc, port]() {
    auto start = GetTickCount64();
    bool warned = false;
    if (port)
      while (WaitForSingleObject(proc, 200) == WAIT_TIMEOUT) {
        try {
          if (!warned && GetTickCount64() - start >= 240000) {
            bus.post({{"pid", pid}, {"timeout", true}});
            warned = true;
          }
          if (listening(port)) {
            bus.post({{"pid", pid}, {"ready", true}});
            break;
          }
        } catch (...) {
          break;
        }
      }
    WaitForSingleObject(proc, INFINITE);
    DWORD code;
    GetExitCodeProcess(proc, &code);
    CloseHandle(proc);
    bus.post({{"pid", pid}, {"exited", true}, {"code", code}});
  }).detach();
  return pid;
}
static json win_call(string op, string a, string b) {
  if (op == "http" || op == "download")
    return fetch(a, b, op == "download");
  if (op == "port")
    return listening(stoi(a));
  if (op == "spawn")
    return spawn_child(a, json::parse(b));
  if (op == "stop" || op == "release") {
    DWORD pid = stoul(a);
    auto it = children.find(pid);
    if (it == children.end())
      return false;
    auto handle = it->second;
    if (op == "stop" && WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) {
      FreeConsole();
      require(AttachConsole(pid), "无法连接服务端控制台，请手动停止");
      SetConsoleCtrlHandler([](DWORD) -> BOOL { return TRUE; }, TRUE);
      BOOL sent = GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, 0);
      if (sent) {
        Sleep(100);
        WaitForSingleObject(handle, 15000);
      }
      FreeConsole();
      require(WaitForSingleObject(handle, 0) == WAIT_OBJECT_0, "服务端仍在运行，未强制终止");
    }
    CloseHandle(handle);
    children.erase(it);
    return true;
  }
  if (op == "shutdown") {
    lock_guard<mutex> lock(bus.mu);
    bus.closed = true;
    bus.cv.notify_all();
    return true;
  }
  unique_lock<mutex> lock(bus.mu);
  bus.cv.wait(lock, [] { return bus.closed || !bus.events.empty(); });
  if (bus.closed)
    return nullptr;
  auto result = std::move(bus.events.front());
  bus.events.pop_front();
  return result;
}
