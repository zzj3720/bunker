#include <sstream>
#define NOMINMAX
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#include <winhttp.h>
#include <wincrypt.h>
#include <nlohmann/json.hpp>
#else
#include "../../../deps/json.hpp"
#endif
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <thread>
#include <regex>
#include <chrono>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <zlib.h>
namespace fs = std::filesystem;
using namespace std;
using json = nlohmann::json;
static void require(bool ok, string what) {
  if (!ok)
    throw runtime_error(what);
}
static bool link_at(fs::path p) {
#ifdef _WIN32
  auto a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
#else
  return fs::is_symlink(p);
#endif
}
static bool clean(fs::path p) {
  for (; !p.empty() && p != p.root_path(); p = p.parent_path())
    if (link_at(p))
      return false;
  return true;
}
static bool relative_ok(string s) {
  if (s.empty() || s[0] == '/' || s.find_first_of(":\\*?\"<>|") != string::npos ||
      s.find('\0') != string::npos)
    return false;
  static const regex device("^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\..*)?$", regex::icase);
  for (auto part : fs::u8path(s)) {
    auto name = part.u8string();
    if (name.empty() || name.back() == '.' || name.back() == ' ' || regex_match(name, device))
      return false;
  }
  return true;
}
static void write_atomic(fs::path p, const char *buf, size_t n) {
  fs::create_directories(p.parent_path());
  auto tmp = p;
  tmp += ".tmp-" + to_string(chrono::steady_clock::now().time_since_epoch().count());
  require(!fs::exists(tmp) && clean(tmp), "临时文件冲突");
  try {
    ofstream f(tmp, ios::binary);
    f.exceptions(ios::badbit | ios::failbit);
    f.write(buf, n);
    f.close();
    fs::rename(tmp, p);
  } catch (...) {
    fs::remove(tmp);
    throw;
  }
}
#ifdef _WIN32
#include "win.h"
#endif
static json platform(string op, string a, string b, const char *buf, size_t n) {
  if (op == "plain") {
    static regex ansi("\\x1b\\[[0-9;]*m");
    return regex_replace(a, ansi, "");
  }
  if (op == "clock") {
    auto t = time(nullptr);
    char clock[10];
    strftime(clock, sizeof clock, "%H:%M:%S", localtime(&t));
    return clock;
  }
  if (op == "date") {
    auto now = chrono::system_clock::now();
    auto t = chrono::system_clock::to_time_t(now);
    char date[30];
    strftime(date, sizeof date, "%Y%m%d-%H%M%S-", gmtime(&t));
    return string(date) +
           to_string(1000 +
                     chrono::duration_cast<chrono::milliseconds>(now.time_since_epoch()).count() % 1000)
               .substr(1);
  }
  if (op == "test_env" && (a == "BUNKER_FIXTURES" || a == "BUNKER_TEST_FAKE")) {
    auto value = getenv(a.c_str());
    return value ? value : "";
  }
#ifdef _WIN32
  if (op == "windows")
    return true;
#endif
  if (op == "now")
    return chrono::duration_cast<chrono::milliseconds>(chrono::system_clock::now().time_since_epoch())
        .count();
  if (op == "temp")
    return fs::canonical(fs::temp_directory_path()).u8string();
  if (op == "safe")
    return relative_ok(a);
  if (op == "validate") {
    try {
      auto value = json::parse(a, nullptr, true, b == "jsonc");
      return "";
    } catch (json::parse_error &e) {
      auto line = 1 + count(a.begin(), a.begin() + min(a.size(), e.byte - 1), '\n');
      return "第 " + to_string(line) + " 行：检查引号、逗号或括号。" + e.what();
    }
  }
  if (op == "match") {
    smatch m;
    json out = json::array();
    if (regex_search(a, m, regex(b, regex::icase)))
      for (auto &x : m)
        out.push_back(x.str());
    return out;
  }
  if (op == "split") {
    json out = json::array();
    istringstream in(a);
    string s;
    while (getline(in, s, b.at(0)))
      out.push_back(s);
    return out;
  }
  if (op == "sleep") {
    this_thread::sleep_for(chrono::milliseconds(stoi(a)));
    return true;
  }
#ifdef _WIN32
  if (op == "http" || op == "download" || op == "port" || op == "wait" || op == "shutdown" ||
      op == "stop" || op == "release" || op == "spawn")
    return win_call(op, a, b);
#endif
  auto p = fs::u8path(a);
  if (op == "file" || op == "dir" || op == "exists") {
    error_code ec;
    if (!clean(p))
      return false;
    return op == "file"  ? fs::is_regular_file(p, ec)
           : op == "dir" ? fs::is_directory(p, ec)
                         : fs::exists(p, ec);
  }
  require(!a.empty() && a.find('\0') == string::npos && clean(p), "路径包含链接或无效字符");
  if (op == "list" || op == "tree") {
    vector<string> result;
    if (fs::is_directory(p)) {
      if (op == "list") {
        for (auto &e : fs::directory_iterator(p))
          if (!link_at(e.path()))
            result.push_back(e.path().filename().u8string());
      } else
        for (auto i = fs::recursive_directory_iterator(p); i != fs::recursive_directory_iterator(); ++i) {
          if (link_at(i->path()))
            i.disable_recursion_pending();
          else if (i->is_regular_file())
            result.push_back(i->path().lexically_relative(p).generic_u8string());
        }
    }
    sort(result.begin(), result.end());
    return result;
  }
  if (op == "size")
    return fs::file_size(p);
  if (op == "read") {
    require(fs::file_size(p) <= 128 << 20, "文件过大");
    ifstream f(p, ios::binary);
    require(f.good(), "无法读取文件");
    string s((istreambuf_iterator<char>(f)), {});
    require(!f.bad(), "读取失败");
    if (s.substr(0, 3) == "\xef\xbb\xbf")
      s.erase(0, 3);
    return s;
  }
  if (op == "write" || op == "bytes") {
    write_atomic(p, op == "write" ? b.data() : buf, op == "write" ? b.size() : n);
    return true;
  }
  if (op == "mkdir") {
    fs::create_directories(p);
    return true;
  }
  if (op == "remove") {
    require(p.has_filename() && p != p.root_path(), "路径无效");
    fs::remove_all(p);
    return true;
  }
  if (op == "backup") {
    require(clean(fs::u8path(b)), "备份路径异常");
    fs::copy_file(p, fs::u8path(b), fs::copy_options::overwrite_existing);
    return true;
  }
  if (op == "copy" || op == "move") {
    auto dest = fs::u8path(b);
    require(clean(dest) && !fs::exists(dest), "目标已存在或包含链接");
    fs::create_directories(dest.parent_path());
    if (op == "copy")
      fs::copy_file(p, dest);
    else
      fs::rename(p, dest);
    return true;
  }
#ifdef _WIN32
  if (op == "base64") {
    DWORD len = 0;
    require(CryptStringToBinaryA(b.data(), b.size(), CRYPT_STRING_BASE64, nullptr, &len, nullptr, nullptr),
            "base64");
    vector<BYTE> data(len);
    require(
        CryptStringToBinaryA(b.data(), b.size(), CRYPT_STRING_BASE64, data.data(), &len, nullptr, nullptr),
        "base64");
    write_atomic(p, (char *)data.data(), len);
    return true;
  }
  if (op == "extract")
    return unpack(p, fs::u8path(b));
  if (op == "metadata")
    return clr(p);
  if (op == "version") {
    DWORD zero = 0;
    vector<char> data(GetFileVersionInfoSizeW(p.c_str(), &zero));
    VS_FIXEDFILEINFO *v;
    UINT len;
    if (!data.empty() && GetFileVersionInfoW(p.c_str(), 0, data.size(), data.data()) &&
        VerQueryValueW(data.data(), L"\\", (LPVOID *)&v, &len)) {
      auto ms = v->dwFileVersionMS, ls = v->dwFileVersionLS;
      return to_string(HIWORD(ms)) + "." + to_string(LOWORD(ms)) + "." + to_string(HIWORD(ls)) +
             (LOWORD(ls) ? "." + to_string(LOWORD(ls)) : "");
    }
    return "";
  }
#endif
  throw runtime_error("平台接口不可用：" + op);
}
extern "C" char *bk_native(const char *raw, int64_t len, const char *buf, int64_t n) {
  string result;
  try {
    auto args = json::parse(raw, raw + len);
    result = json{{"data", platform(args[0], args[1], args[2], buf, n)}}.dump(
        -1, ' ', false, json::error_handler_t::replace);
  } catch (exception &e) {
    result = json{{"error", e.what()}}.dump(-1, ' ', false, json::error_handler_t::replace);
  }
  auto out = (char *)malloc(result.size() + 1);
  memcpy(out, result.c_str(), result.size() + 1);
  return out;
}
