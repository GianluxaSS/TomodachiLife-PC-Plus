// Tomodachi Life: Living the Dream - PC Recomp Launcher
// Dashboard a 2 colonne con tema Giorno/Notte, Mod Manager (mods.txt + rilevatore conflitti RomFS),
// Profili Multi-Isola, Backup automatici rotanti, Importazione/Esportazione Mii (.ltd/.charinfo/.ffsd/QR/Studio),
// Impostazioni grafiche avanzate, Online Relay UDP (SU v1) & Co-op Co-pilot, e Distribuzione sicura.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define _CRT_SECURE_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wincrypt.h>
#include <urlmon.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"
#include "paint.h"
#include "mii_ltd.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include "../runtime/nnpad_default_ini.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifndef LAUNCHER_VERSION
#define LAUNCHER_VERSION "1.0.3-plus"
#endif

namespace {

namespace fs = std::filesystem;

fs::path g_self, g_work, g_build, g_repo, g_ini, g_pads_ini, g_launcher_ini;
fs::path g_userdata, g_saves, g_cache, g_exe, g_play_exe;
fs::path g_mods_txt, g_mods_dir, g_profiles_dir, g_exports_dir, g_relay_py, g_mii_helper_py;
fs::path g_override_save;

const wchar_t* const kReleases = L"https://github.com/GianluxaSS/TomodachiLife-PC-Plus/releases";

void paths_init() {
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(nullptr, p, MAX_PATH);
    g_self = fs::path(p);
    g_work = g_self.parent_path();
    g_build = g_work.parent_path();
    g_repo = g_build.parent_path();
    g_ini = g_build / "config" / "graphics.ini";
    g_pads_ini = g_build / "config" / "controllers.ini";
    g_launcher_ini = g_build / "config" / "launcher.ini";
    g_mods_txt = g_build / "config" / "mods.txt";
    g_mods_dir = g_build / "mods";
    g_profiles_dir = g_build / "profiles";
    g_exports_dir = g_build / "exports" / "miis";
    g_userdata = g_build / "userdata";
    g_saves = g_build / "saves";
    g_cache = g_build / "cache" / "shaders";
    g_exe = g_work / "tomodachi_native.exe";
    g_play_exe = g_work / "tomodachi_play.exe";
    g_relay_py = g_repo / "tools" / "relay_server.py";
    g_mii_helper_py = g_repo / "scripts" / "mii_import_helper.py";
}

bool is_file(const fs::path& p) { std::error_code e; return fs::is_regular_file(p, e); }
bool is_dir(const fs::path& p) { std::error_code e; return fs::is_directory(p, e); }
float ease(float a, float b, float dt, float speed = 16.0f) { return a + (b - a) * std::min(1.0f, dt * speed); }

std::string timestamp_now() {
    time_t now = time(nullptr);
    tm lt{};
    localtime_s(&lt, &now);
    char buf[32];
    strftime(buf, sizeof buf, "%Y%m%d_%H%M%S", &lt);
    return buf;
}

/* ------------------------------------------------------------------ --bootstrap (private Python) */
namespace boot {
const wchar_t* const kEmbedUrl = L"https://www.python.org/ftp/python/3.13.16/python-3.13.16-embed-amd64.zip";
const char* const kEmbedSha = "97dae5274cc54867065e8d5a3226e48c35017ed332a0fdb0e27d5b5821961297";
const struct { const wchar_t* url; const char* file; const char* sha; } kWheels[] = {
    {L"https://files.pythonhosted.org/packages/d9/82/b9c06c870f3bd8767c201f1edbdf9e8dc34be5b0fbc5682c4f80fe948475/zstandard-0.25.0-cp313-cp313-win_amd64.whl",
     "zstandard-0.25.0-cp313-cp313-win_amd64.whl", "1f830a0dac88719af0ae43b8b2d6aef487d437036468ef3c2ea59c51f9d55fd5"},
    {L"https://files.pythonhosted.org/packages/d7/ed/1b16fb66a37e1b9e41370b93b2c614c7da761a5b2a41dc333f7af4639962/pillow-13.0.0-cp313-cp313-win_amd64.whl",
     "pillow-13.0.0-cp313-cp313-win_amd64.whl", "9dda0788a9932776a75d8bcc020076edc308ce2508b51f6739a45e3158b3fc42"},
    {L"https://files.pythonhosted.org/packages/80/18/3f8c882d5f729310c99aa784a51b329d4791efd3c43374ed4ef6f57806a4/pycryptodome-4.1.0-cp39-abi3-win_amd64.whl",
     "pycryptodome-4.1.0-cp39-abi3-win_amd64.whl", "f7bb8fcbfd72c840a17b67543b984018ead3247f7054bb729e24a8dda436eb35"},
    {L"https://files.pythonhosted.org/packages/18/e0/f06028aea741bbecb2a7e9648f4643235279a770c7ffaf70bd4860c73661/lz4-4.4.5-cp313-cp313-win_amd64.whl",
     "lz4-4.4.5-cp313-cp313-win_amd64.whl", "da68497f78953017deb20edff0dba95641cc86e7423dfadf7c0264e1ac60dc22"},
};

void say(const std::string& s) { printf("%s\n", s.c_str()); fflush(stdout); }
std::wstring quote(const fs::path& p) { const std::wstring w = p.wstring(); return L"\"" + w + (!w.empty() && w.back() == L'\\' ? L"\\" : L"") + L"\""; }

std::string sha256(const fs::path& p) {
    std::string out;
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    FILE* f = _wfopen(p.wstring().c_str(), L"rb");
    if (f && CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h)) {
        std::vector<unsigned char> buf(1 << 16);
        bool ok = true;
        for (size_t n; ok && (n = fread(buf.data(), 1, buf.size(), f)) > 0;) ok = CryptHashData(h, buf.data(), (DWORD)n, 0) != 0;
        unsigned char d[32];
        DWORD dn = sizeof d;
        if (ok && !ferror(f) && CryptGetHashParam(h, HP_HASHVAL, d, &dn, 0))
            for (DWORD i = 0; i < dn; i++) { char x[3]; snprintf(x, sizeof x, "%02x", d[i]); out += x; }
    }
    if (h) CryptDestroyHash(h);
    if (prov) CryptReleaseContext(prov, 0);
    if (f) fclose(f);
    return out;
}

bool fetch(const wchar_t* url, const fs::path& file, const char* sha) {
    if (is_file(file) && sha256(file) == sha) return true;
    std::error_code e;
    fs::remove(file, e);
    const std::string name = file.filename().u8string();
    say("Downloading " + name + " ...");
    const HRESULT hr = URLDownloadToFileW(nullptr, url, file.wstring().c_str(), 0, nullptr);
    if (FAILED(hr)) { char m[64]; snprintf(m, sizeof m, "0x%08lx", (unsigned long)hr); say("Download " + name + " fallito (" + m + ")."); return false; }
    const std::string got = sha256(file);
    if (got != sha) { fs::remove(file, e); say("SHA-256 non corrispondente per " + name); return false; }
    return true;
}

int run(const std::wstring& cmd, const fs::path& dir = g_repo) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi{};
    std::wstring c = cmd;
    if (!CreateProcessW(nullptr, c.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.wstring().c_str(), &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

bool unzip(const fs::path& zip, const fs::path& dir) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::error_code e;
    const fs::path here = dir / "tomodachi_unpack.zip";
    fs::copy_file(zip, here, fs::copy_options::overwrite_existing, e);
    if (e) { say("Errore copia " + zip.filename().u8string()); return false; }
    const int code = run(quote(fs::path(sys) / "tar.exe") + L" -m -xf tomodachi_unpack.zip", dir);
    fs::remove(here, e);
    return code == 0;
}

bool python_ok(const fs::path& exe) { return is_file(exe) && run(quote(exe) + L" -c \"import zstandard, PIL, Crypto, lz4\"") == 0; }

bool site_on(const fs::path& py) {
    std::error_code e;
    for (const auto& de : fs::directory_iterator(py, e)) {
        const std::wstring n = de.path().filename().wstring();
        if (n.rfind(L"python", 0) != 0 || n.size() < 5 || n.compare(n.size() - 5, 5, L"._pth")) continue;
        std::string txt, out;
        if (FILE* f = _wfopen(de.path().wstring().c_str(), L"rb")) { char b[4096]; for (size_t k; (k = fread(b, 1, sizeof b, f)) > 0;) txt.append(b, k); fclose(f); }
        for (size_t i = 0; i < txt.size();) {
            size_t j = txt.find('\n', i);
            std::string line = txt.substr(i, j == std::string::npos ? std::string::npos : j - i);
            i = j == std::string::npos ? txt.size() : j + 1;
            const size_t a = line.find_first_not_of(" \t"), b = a == std::string::npos ? a : line.find_first_not_of(" \t", a + 1);
            if (a != std::string::npos && line[a] == '#' && b != std::string::npos && line.compare(b, 11, "import site") == 0) line = line.substr(b);
            out += line + (j == std::string::npos ? "" : "\n");
        }
        FILE* f = _wfopen(de.path().wstring().c_str(), L"wb");
        if (!f) return false;
        fwrite(out.data(), 1, out.size(), f);
        fclose(f);
        return true;
    }
    return false;
}

bool packages(const fs::path& dl, const fs::path& py, const fs::path& exe) {
    const fs::path site = py / "Lib" / "site-packages";
    std::error_code e;
    if (!site_on(py)) { say("python._pth non trovato."); return false; }
    fs::create_directories(site, e);
    for (const auto& w : kWheels) {
        const fs::path whl = dl / w.file;
        if (!fetch(w.url, whl, w.sha) || !unzip(whl, site)) return false;
    }
    if (FILE* f = _wfopen((site / "ssbu_scriptdir.pth").wstring().c_str(), L"wb")) {
        fputs("import sys, os; a = sys.argv[0] if sys.argv else ''; (a and os.path.isfile(a) and sys.path.insert(0, os.path.dirname(os.path.abspath(a))))\r\n", f);
        fclose(f);
    }
    return python_ok(exe);
}

int make_shortcut(char** a) {
    static const CLSID kShellLink = {0x00021401, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    fs::path dir;
    const std::string where = a[0];
    if (where == "@desktop" || where == "@programs") {
        wchar_t w[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, where == "@desktop" ? CSIDL_DESKTOPDIRECTORY : CSIDL_PROGRAMS, nullptr, 0, w))) return 1;
        dir = w;
    } else dir = fs::u8path(where);
    std::error_code e;
    fs::create_directories(dir, e);
    const fs::path lnk = dir / fs::u8path(a[1]);
    IShellLinkW* sl = nullptr;
    HRESULT hr = CoCreateInstance(kShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), (void**)&sl);
    if (SUCCEEDED(hr)) {
        sl->SetPath(fs::u8path(a[2]).wstring().c_str());
        sl->SetWorkingDirectory(fs::u8path(a[3]).wstring().c_str());
        sl->SetDescription(fs::u8path(a[4]).wstring().c_str());
        if (a[5][0]) sl->SetIconLocation(fs::u8path(a[5]).wstring().c_str(), 0);
        IPersistFile* pf = nullptr;
        hr = sl->QueryInterface(__uuidof(IPersistFile), (void**)&pf);
        if (SUCCEEDED(hr)) { hr = pf->Save(lnk.wstring().c_str(), TRUE); pf->Release(); }
        sl->Release();
    }
    return FAILED(hr);
}

int bootstrap() {
    const fs::path dl = g_build / "downloads", py = g_repo / "deps" / "python", exe = py / "python.exe";
    std::error_code e;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (!python_ok(exe)) {
        fs::create_directories(dl, e);
        const fs::path zip = dl / "python-3.13.16-embed-amd64.zip";
        if (!fetch(kEmbedUrl, zip, kEmbedSha)) return 1;
        fs::remove_all(py, e);
        fs::create_directories(py, e);
        if (!unzip(zip, py) || !packages(dl, py, exe)) { fs::remove_all(py, e); return 1; }
    }
    fs::create_directories(g_build, e);
    if (FILE* f = _wfopen((g_build / "python_path.txt").wstring().c_str(), L"wb")) { fputs(exe.u8string().c_str(), f); fputs("\r\n", f); fclose(f); }
    say("Python dell'installer pronto.");
    return 0;
}
} // namespace boot

void open_path(const fs::path& p) { ShellExecuteW(nullptr, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
void edit_text_file(const fs::path& p) { ShellExecuteW(nullptr, L"open", L"notepad.exe", p.wstring().c_str(), nullptr, SW_SHOWNORMAL); }

/* ------------------------------------------------------------------ Ini helper */
struct Ini {
    fs::path path;
    std::vector<std::string> lines;
    void load(const fs::path& p) {
        path = p;
        lines.clear();
        if (FILE* f = _wfopen(p.wstring().c_str(), L"rb")) {
            char buf[1024];
            while (fgets(buf, sizeof buf, f)) {
                std::string s = buf;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                lines.push_back(s);
            }
            fclose(f);
        }
    }
    int find(const std::string& key) const {
        for (size_t i = 0; i < lines.size(); ++i) {
            const char* s = lines[i].c_str();
            while (*s == ' ' || *s == '\t') s++;
            if (*s == ';' || *s == '#') continue;
            if (!strncmp(s, key.c_str(), key.size()) && (s[key.size()] == ' ' || s[key.size()] == '=' || s[key.size()] == '\t')) return int(i);
        }
        return -1;
    }
    std::string get(const std::string& key, const std::string& def) const {
        const int i = find(key);
        if (i < 0) return def;
        size_t eq = lines[i].find('=');
        if (eq == std::string::npos) return def;
        std::string v = lines[i].substr(eq + 1);
        if (size_t c = v.find_first_of(";#"); c != std::string::npos) v.resize(c);
        const size_t a = v.find_first_not_of(" \t"), b = v.find_last_not_of(" \t");
        return a == std::string::npos ? std::string() : v.substr(a, b - a + 1);
    }
    void set(const std::string& key, const std::string& val) {
        load(path);
        const std::string line = key + " = " + val;
        if (int i = find(key); i >= 0) lines[i] = line;
        else lines.push_back(line);
        save();
    }
    bool save() const {
        std::error_code ec;
        if (!path.parent_path().empty()) fs::create_directories(path.parent_path(), ec);
        FILE* f = _wfopen(path.wstring().c_str(), L"wb");
        if (!f) return false;
        for (const std::string& l : lines) fprintf(f, "%s\r\n", l.c_str());
        fclose(f);
        return true;
    }
};

/* ------------------------------------------------------------------ Filesystem & Saves */
long long dir_size(const fs::path& dir, fs::file_time_type* newest) {
    long long total = 0;
    std::error_code e;
    for (auto it = fs::recursive_directory_iterator(dir, e); !e && it != fs::recursive_directory_iterator(); it.increment(e)) {
        if (!it->is_regular_file(e)) continue;
        total += (long long)it->file_size(e);
        if (newest && it->last_write_time(e) > *newest) *newest = it->last_write_time(e);
    }
    return total;
}
std::string when(fs::file_time_type t) {
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    const time_t tt = std::chrono::system_clock::to_time_t(sys);
    tm lt{};
    localtime_s(&lt, &tt);
    char b[32];
    strftime(b, sizeof b, "%d/%m %H:%M", &lt);
    return b;
}
bool shell_op(UINT func, const fs::path& from, const fs::path& to = {}) {
    std::wstring f = from.wstring(), t = to.wstring();
    f.push_back(0); t.push_back(0);
    SHFILEOPSTRUCTW op{};
    op.wFunc = func; op.pFrom = f.c_str(); op.pTo = to.empty() ? nullptr : t.c_str();
    op.fFlags = FOF_NOCONFIRMATION | FOF_NOCONFIRMMKDIR | FOF_NOERRORUI | FOF_SILENT | (func == FO_DELETE ? FOF_ALLOWUNDO : 0);
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}
bool copy_contents(const fs::path& from, const fs::path& to) { std::error_code ec; fs::create_directories(to, ec); return shell_op(FO_COPY, from / "*", to); }
bool recycle(const fs::path& p) { return shell_op(FO_DELETE, p); }

/* ------------------------------------------------------------------ Small JSON reader */
struct Json {
    enum Kind { kNull, kBool, kNum, kStr, kArr, kObj } kind = kNull;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::vector<std::pair<std::string, Json>> o;
    const Json& operator[](const char* key) const {
        static const Json none;
        for (const auto& kv : o) if (kv.first == key) return kv.second;
        return none;
    }
    std::string str() const { return kind == kStr ? s : std::string(); }
};
struct JsonReader {
    const char *p, *e;
    void ws() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++; }
    bool word(const char* w) { const size_t n = strlen(w); if (size_t(e - p) < n || memcmp(p, w, n)) return false; p += n; return true; }
    static void utf8(std::string& out, unsigned c) {
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | c >> 6); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | c >> 12); out += char(0x80 | (c >> 6 & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | c >> 18); out += char(0x80 | (c >> 12 & 0x3F)); out += char(0x80 | (c >> 6 & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    bool hex4(unsigned& c) {
        if (e - p < 4) return false;
        c = 0;
        for (int i = 0; i < 4; i++) { const char h = *p++; c = c << 4 | unsigned(isdigit((unsigned char)h) ? h - '0' : (tolower((unsigned char)h) - 'a' + 10)); }
        return true;
    }
    bool string(std::string& out) {
        if (p >= e || *p != '"') return false;
        for (p++; p < e && *p != '"'; ) {
            if (*p != '\\') { out += *p++; continue; }
            if (++p >= e) return false;
            const char c = *p++;
            if (c == 'u') {
                unsigned u = 0, lo = 0;
                if (!hex4(u)) return false;
                if (u >= 0xD800 && u < 0xDC00 && e - p >= 6 && p[0] == '\\' && p[1] == 'u') { p += 2; if (!hex4(lo)) return false; u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); }
                utf8(out, u);
            } else out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
        }
        if (p >= e) return false;
        p++;
        return true;
    }
    bool value(Json& v, int depth = 0) {
        ws();
        if (p >= e || depth > 64) return false;
        if (*p == '{') {
            v.kind = Json::kObj; p++; ws();
            if (p < e && *p == '}') { p++; return true; }
            for (;;) {
                std::string k; ws(); if (!string(k)) return false; ws(); if (p >= e || *p++ != ':') return false;
                v.o.emplace_back(std::move(k), Json());
                if (!value(v.o.back().second, depth + 1)) return false;
                ws(); if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == '}') { p++; return true; }
                return false;
            }
        }
        if (*p == '[') {
            v.kind = Json::kArr; p++; ws();
            if (p < e && *p == ']') { p++; return true; }
            for (;;) {
                v.a.emplace_back();
                if (!value(v.a.back(), depth + 1)) return false;
                ws(); if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == ']') { p++; return true; }
                return false;
            }
        }
        if (*p == '"') { v.kind = Json::kStr; return string(v.s); }
        if (word("true")) { v.kind = Json::kBool; v.b = true; return true; }
        if (word("false")) { v.kind = Json::kBool; return true; }
        if (word("null")) return true;
        char* end = nullptr;
        v.n = strtod(p, &end);
        if (end == p) return false;
        v.kind = Json::kNum; p = end;
        return true;
    }
};
Json parse_json(const std::string& text) {
    JsonReader r{text.data(), text.data() + text.size()};
    Json v;
    if (!r.value(v)) v = Json();
    return v;
}

/* ------------------------------------------------------------------ Child process */
class Child {
public:
    ~Child() { stop(); }
    bool start(const std::wstring& cmd, const fs::path& cwd, const fs::path& log) {
        stop();
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE rd = nullptr, wr = nullptr;
        if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = si.hStdError = wr;
        si.hStdInput = nul;
        PROCESS_INFORMATION pi{};
        std::wstring c = cmd;
        const BOOL ok = CreateProcessW(nullptr, c.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, cwd.wstring().c_str(), &si, &pi);
        CloseHandle(wr);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (!ok) { CloseHandle(rd); return false; }
        job_ = CreateJobObjectW(nullptr, nullptr);
        if (job_) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &li, sizeof li);
            AssignProcessToJobObject(job_, pi.hProcess);
        }
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        proc_ = pi.hProcess;
        std::error_code e;
        if (!log.empty()) fs::create_directories(log.parent_path(), e);
        FILE* lf = log.empty() ? nullptr : _wfopen(log.wstring().c_str(), L"ab");
        reader_ = std::thread([this, rd, lf] {
            char buf[4096];
            std::string part;
            DWORD n = 0;
            while (ReadFile(rd, buf, sizeof buf, &n, nullptr) && n) {
                if (lf) { fwrite(buf, 1, n, lf); fflush(lf); }
                part.append(buf, n);
                for (size_t i; (i = part.find('\n')) != std::string::npos; part.erase(0, i + 1)) {
                    std::string line = part.substr(0, i);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    std::lock_guard<std::mutex> lock(m_);
                    lines_.push_back(std::move(line));
                }
            }
            if (!part.empty()) { std::lock_guard<std::mutex> lock(m_); lines_.push_back(part); }
            if (lf) fclose(lf);
            CloseHandle(rd);
        });
        return true;
    }
    bool running() const { return proc_ && WaitForSingleObject(proc_, 0) == WAIT_TIMEOUT; }
    bool started() const { return proc_ != nullptr; }
    int finish() {
        if (reader_.joinable()) reader_.join();
        DWORD code = 1;
        if (proc_) { GetExitCodeProcess(proc_, &code); CloseHandle(proc_); proc_ = nullptr; }
        if (job_) { CloseHandle(job_); job_ = nullptr; }
        return int(code);
    }
    std::vector<std::string> take_lines() { std::lock_guard<std::mutex> lock(m_); std::vector<std::string> v; v.swap(lines_); return v; }
    void stop() {
        if (job_) TerminateJobObject(job_, 1);
        else if (proc_) TerminateProcess(proc_, 1);
        if (proc_ || job_ || reader_.joinable()) finish();
        take_lines();
    }
private:
    HANDLE job_ = nullptr, proc_ = nullptr;
    std::thread reader_;
    std::mutex m_;
    std::vector<std::string> lines_;
};

Image load_image(SDL_Renderer* r, const fs::path& path) {
    int w = 0, h = 0, n = 0;
    FILE* f = _wfopen(path.wstring().c_str(), L"rb");
    if (!f) return {};
    stbi_uc* px = stbi_load_from_file(f, &w, &h, &n, 4);
    fclose(f);
    if (!px) return {};
    SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, nullptr, px, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    stbi_image_free(px);
    return {t, float(w), float(h)};
}

/* ------------------------------------------------------------------ Network IP discovery (LAN / Tailscale / ZeroTier / Radmin) */
struct NetIface {
    std::string tag;
    std::string ip;
    std::string adapter;
};

std::vector<NetIface> detect_ipv4() {
    std::vector<NetIface> out;
    ULONG sz = 16384;
    std::vector<uint8_t> buf(sz);
    auto* aa = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
    DWORD rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa, &sz);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(sz);
        aa = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa, &sz);
    }
    if (rc != NO_ERROR) return out;

    for (auto* a = aa; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::string desc;
        if (a->Description) {
            int need = WideCharToMultiByte(CP_UTF8, 0, a->Description, -1, nullptr, 0, nullptr, nullptr);
            if (need > 0) { desc.resize(size_t(need - 1)); WideCharToMultiByte(CP_UTF8, 0, a->Description, -1, desc.data(), need, nullptr, nullptr); }
        }
        std::string low = desc;
        std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            if (!u->Address.lpSockaddr || u->Address.lpSockaddr->sa_family != AF_INET) continue;
            auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            char ipbuf[64] = "";
            inet_ntop(AF_INET, &sin->sin_addr, ipbuf, sizeof ipbuf);
            const uint32_t iph = ntohl(sin->sin_addr.s_addr);
            if ((iph & 0xFF000000u) == 0x7F000000u || (iph & 0xFFFF0000u) == 0xA9FE0000u) continue;
            std::string tag = "LAN";
            if (low.find("tailscale") != std::string::npos || (iph >= 0x64400000u && iph <= 0x647FFFFFu)) tag = "Tailscale VPN";
            else if (low.find("zerotier") != std::string::npos) tag = "ZeroTier VPN";
            else if (low.find("radmin") != std::string::npos || (iph >> 24) == 26) tag = "Radmin VPN";
            else if (low.find("hamachi") != std::string::npos || (iph >> 24) == 25) tag = "Hamachi VPN";
            out.push_back({tag, ipbuf, desc});
        }
    }
    return out;
}

/* ------------------------------------------------------------------ Mod data & RomFS conflict scanner */
struct ModInfo {
    std::string folder;
    bool enabled = true;
    int romfs_files = 0;
    int exefs_files = 0;
    std::vector<std::string> rel_paths;
};

struct ConflictEntry {
    std::string rel_path;
    std::string winner;
    std::vector<std::string> mods;
};

/* ------------------------------------------------------------------ Theme & Settings */
struct ThemePalette {
    Color bg_top, bg_bot, ocean_top, ocean_bot, hill1, hill2, orb;
    Color card_bg, card_border, card_alt_bg;
    Color header_bg, header_border;
    Color row_hover, row_accent;
    Color ink, ink_dim, ink_muted;
    Color accent, accent_soft, gold, good, bad, badge_bg;
    Color pill_on, pill_off, pill_knob;
};

const ThemePalette& get_palette(bool dark) {
    static const ThemePalette kLight{
        {0.84f, 0.92f, 0.99f, 1}, {0.97f, 0.95f, 0.90f, 1}, {0.36f, 0.72f, 0.89f, 0.55f}, {0.22f, 0.58f, 0.78f, 0.65f},
        {0.58f, 0.82f, 0.56f, 0.65f}, {0.42f, 0.70f, 0.44f, 0.78f}, {1.00f, 0.88f, 0.52f, 0.95f},
        {0.99f, 0.98f, 0.96f, 0.91f}, {0.82f, 0.85f, 0.90f, 0.90f}, {0.94f, 0.95f, 0.97f, 0.95f},
        {0.99f, 0.99f, 0.98f, 0.92f}, {0.84f, 0.87f, 0.92f, 0.85f},
        {0.96f, 0.92f, 0.86f, 0.96f}, {0.91f, 0.42f, 0.22f, 1.0f},
        {0.10f, 0.13f, 0.20f, 1.0f}, {0.34f, 0.40f, 0.50f, 1.0f}, {0.50f, 0.56f, 0.64f, 1.0f},
        {0.91f, 0.42f, 0.22f, 1.0f}, {0.91f, 0.42f, 0.22f, 0.14f}, {0.78f, 0.50f, 0.06f, 1.0f}, {0.12f, 0.58f, 0.34f, 1.0f}, {0.82f, 0.22f, 0.24f, 1.0f}, {0.88f, 0.91f, 0.95f, 0.95f},
        {0.16f, 0.68f, 0.42f, 1.0f}, {0.76f, 0.80f, 0.86f, 1.0f}, {1.00f, 1.00f, 1.00f, 1.0f},
    };
    static const ThemePalette kDark{
        {0.05f, 0.08f, 0.15f, 1}, {0.09f, 0.13f, 0.22f, 1}, {0.08f, 0.22f, 0.38f, 0.65f}, {0.04f, 0.12f, 0.24f, 0.80f},
        {0.11f, 0.25f, 0.26f, 0.65f}, {0.08f, 0.18f, 0.20f, 0.80f}, {0.88f, 0.92f, 1.00f, 0.88f},
        {0.08f, 0.11f, 0.17f, 0.92f}, {0.22f, 0.28f, 0.40f, 0.78f}, {0.11f, 0.15f, 0.23f, 0.94f},
        {0.08f, 0.11f, 0.18f, 0.92f}, {0.22f, 0.28f, 0.40f, 0.78f},
        {0.15f, 0.20f, 0.30f, 0.96f}, {0.98f, 0.55f, 0.32f, 1.0f},
        {0.94f, 0.96f, 0.99f, 1.0f}, {0.67f, 0.73f, 0.84f, 1.0f}, {0.48f, 0.55f, 0.66f, 1.0f},
        {0.98f, 0.55f, 0.32f, 1.0f}, {0.98f, 0.55f, 0.32f, 0.18f}, {0.98f, 0.76f, 0.28f, 1.0f}, {0.30f, 0.85f, 0.54f, 1.0f}, {0.96f, 0.40f, 0.42f, 1.0f}, {0.16f, 0.21f, 0.31f, 0.95f},
        {0.24f, 0.76f, 0.48f, 1.0f}, {0.26f, 0.31f, 0.41f, 1.0f}, {0.96f, 0.97f, 1.00f, 1.0f},
    };
    return dark ? kDark : kLight;
}

struct Choice { const char* value; const char* label; };
struct Option { const char* label; const char* key; const char* def; const char* desc; bool is_toggle; std::vector<Choice> choices; };

const std::vector<Option>& options() {
    static const std::vector<Option> o = {
        {"Schermo", "window", "windowed", "Finestra ridimensionabile, senza bordi o schermo intero.", false,
         {{"windowed", "Finestra"}, {"borderless", "Senza bordi"}, {"fullscreen", "Schermo intero"}}},
        {"Dimensione finestra", "size", "1280x720", "Dimensione iniziale quando usi la modalità Finestra.", false,
         {{"1280x720", "1280 × 720"}, {"1600x900", "1600 × 900"}, {"1920x1080", "1920 × 1080"}, {"2560x1440", "2560 × 1440"}, {"3840x2160", "3840 × 2160"}}},
        {"Risoluzione interna", "resolution_scale", "1.0", "Scala rendering 3D rispetto a 1080p (riavvio gioco necessario).", false,
         {{"0.5", "540p (0.5×)"}, {"0.6667", "720p (0.67×)"}, {"1.0", "1080p (1.0×)"}, {"1.5", "1620p (1.5×)"}, {"2.0", "4K (2.0×)"}, {"3.0", "Oltre 4K (3.0×)"}}},
        {"Widescreen", "widescreen", "off", "Estende la visuale 3D su schermi ultrawide mantenendo l'UI 16:9.", false,
         {{"off", "No (16:9)"}, {"auto", "Adatta allo schermo"}}},
        {"Filtro anisotropico", "anisotropic_filtering", "game", "Texture più nitide viste di scorcio su OpenGL e Vulkan.", false,
         {{"game", "Gioco"}, {"2", "2×"}, {"4", "4×"}, {"8", "8×"}, {"16", "16×"}}},
        {"Nitidezza (CAS)", "sharpness", "off", "Filtro CAS in tempo reale sui dettagli 3D (OpenGL).", false,
         {{"off", "No"}, {"low", "Leggera"}, {"medium", "Media"}, {"high", "Forte"}}},
        {"Anti-aliasing (FXAA)", "fxaa", "off", "Attenua i bordi scalettati in tempo reale (OpenGL).", true,
         {{"off", "No"}, {"on", "Sì"}}},
        {"Frequenza fotogrammi", "frame_rate", "60", "60 fps fluidi, Auto, oppure 30 fps originali Switch.", false,
         {{"60", "60 fps"}, {"auto", "Auto (60 / 30)"}, {"30", "30 fps originali"}}},
        {"Sincronia verticale", "vsync", "auto", "Sincronizza i fotogrammi col monitor ed evita tearing.", false,
         {{"auto", "Automatica"}, {"display", "Segui monitor"}, {"clock", "Clock stabile 60 Hz"}, {"off", "Disattiva"}}},
        {"Renderer grafico", "renderer", "auto", "Automatico sceglie OpenGL su GPU NVIDIA e Vulkan altrove.", false,
         {{"auto", "Automatico"}, {"opengl", "OpenGL (NVIDIA)"}, {"always_vulkan", "Vulkan"}}},
        {"Overlay FPS (F2)", "frame_time_overlay", "off", "Mostra FPS, grafico frame-time e stato rete in alto a destra.", true,
         {{"off", "No"}, {"on", "Sì"}}},
        {"Menu rapidi (2×)", "fast_menus", "off", "Accelera schermate di caricamento e menu (non i dialoghi Mii).", true,
         {{"off", "No"}, {"on", "Sì"}}},
        {"Avanzamento rapido", "fast_forward", "3", "Moltiplicatore velocità tenendo premuto Tab o L3+R3.", false,
         {{"2", "2×"}, {"3", "3×"}, {"4", "4×"}}},
        {"Volume audio", "volume", "auto", "Livello principale del volume di gioco.", false,
         {{"auto", "Sistema (100%)"}, {"25", "25%"}, {"50", "50%"}, {"75", "75%"}, {"90", "90%"}, {"100", "100%"}}},
        {"Lingua del gioco", "language", "it", "Lingua dei testi e delle voci sintetiche dei Mii.", false,
         {{"auto", "Automatica"}, {"it", "Italiano"}, {"en-US", "Inglese (US)"}, {"en-GB", "Inglese (UK)"}, {"fr", "Francese"}, {"de", "Tedesco"}, {"es", "Spagnolo"}, {"ja", "Giapponese"}}},
        {"Controlli con il mouse", "mouse", "off", "Usa il puntatore per muovere la mano e toccare i Mii.", true,
         {{"off", "No"}, {"on", "Sì"}}},
        {"Co-op Co-pilot", "copilot", "off", "Unisce un secondo controller al Giocatore 1 (locale o Parsec).", true,
         {{"off", "No"}, {"on", "Sì"}}},
        {"Tema interfaccia", "menu_theme", "light", "Aspetto di Launcher e Menu F1 tra Giorno (Chiaro) e Notte (Scuro).", false,
         {{"light", "Giorno (Chiaro)"}, {"dark", "Notte (Scuro)"}}},
    };
    return o;
}

const char* const k_keys[][2] = {
    {"A / Conferma", "Invio / Spazio"},
    {"B / Indietro", "Esc / Backspace"},
    {"X / Menu isola", "X / M"},
    {"Y / Residenti", "Y / R"},
    {"Stick sinistro", "W A S D / Frecce"},
    {"Telecamera", "I J K L"},
    {"Croce direzionale", "Tastierino 4 8 6 2"},
    {"L / R  e  ZL / ZR", "Q / E   ·   Z / C"},
    {"Avanzamento rapido", "Tab (o L3+R3)"},
    {"Menu F1 / FPS F2", "F1 / F2 · F11 Full"},
};

/* ------------------------------------------------------------------ Launcher Class */
enum class Screen { kMain, kMods, kSaves, kMii, kMiiExport, kSettings, kOnline, kControls, kMore, kInstall };

struct Item {
    std::string label, value, hint;
    bool chevrons = false;
    bool is_toggle = false;
    bool toggle_on = false;
};

class Launcher {
public:
    Launcher(SDL_Window* w, SDL_Renderer* r, const std::string& theme_override = "") : window_(w), r_(r), paint_(r) {
        gfx_.load(g_ini);
        lini_.load(g_launcher_ini);
        font_.open({g_work / "fonts" / "launcher.ttf", g_work / "fonts" / "launcher.otf", "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/bahnschrift.ttf"});
        logo_ = load_image(r_, g_work / "title-logo.png");
        background_ = load_image(r_, g_work / "launcher-background.jpg");
        if (!background_.texture) background_ = load_image(r_, g_work / "launcher-background.png");
        if (!theme_override.empty()) dark_ = (theme_override == "dark");
        else dark_ = gfx_.get("menu_theme", "light") == "dark";
        refresh();
    }

    ~Launcher() { stop_relay(); }

    bool running() const { return !quit_; }
    bool game_running() const { return game_.hProcess != nullptr; }
    int auto_result() const { return auto_result_; }
    void auto_install(const std::string& dump) { auto_dump_ = dump; start_setup(); }

    void test_exit(const char* spec) {
        exit_code_ = DWORD(strtoul(spec, nullptr, 0));
        if (const char* c = strchr(spec, ':')) log_ = fs::u8path(c + 1);
        exit_reason_ = exit_reason(exit_code_);
    }

    std::string import_now(const char* dir) { import_save(fs::u8path(dir)); return note_; }

    std::string import_mii_now(const char* file, int slot) {
        load_mii_file(fs::u8path(file));
        if (screen_ != Screen::kMii) return note_;
        const fs::path save_dir = active_save_dir();
        if (slot == -1) {
            if (!ltd::has_temp_slot(save_dir)) return "Slot temporaneo 0x114EFF89 non disponibile in Player.sav.";
            const std::string err = ltd::import_temp(save_dir, ltd_, ltd_path_);
            return err.empty() ? "OK: importato nello slot temporaneo (" + mii_preview_.name + ")." : err;
        }
        for (const auto& r : mii_slots_) {
            if (r.first == slot) {
                const std::string err = ltd::import(save_dir, r.first, ltd_, ltd_path_);
                return err.empty() ? "OK: " + mii_preview_.name + " importato al posto di " + r.second + "." : err;
            }
        }
        return "Nessun Mii presente nello slot " + std::to_string(slot) + ".";
    }

    void play_direct() {
        direct_ = true;
        play();
        if (!game_running()) { direct_ = false; SDL_ShowWindow(window_); SDL_RaiseWindow(window_); }
    }

    void open_screen(const std::string& s) {
        if (s == "mods") go(Screen::kMods);
        else if (s == "saves") go(Screen::kSaves);
        else if (s == "mii") go(Screen::kMii);
        else if (s == "settings") go(Screen::kSettings);
        else if (s == "online") go(Screen::kOnline);
        else if (s == "controls") go(Screen::kControls);
        else if (s == "more") go(Screen::kMore);
        else if (s == "install") { setup_ = Setup::kReady; go(Screen::kInstall); }
        else go(Screen::kMain);
    }

    void event(SDL_Event& e) {
        SDL_ConvertEventToRenderCoordinates(r_, &e);
        switch (e.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (setup_ == Setup::kInstall && !quit_armed_) {
                quit_armed_ = true;
                note_ = "Chiudere interromperà l'installazione (potrai riprenderla dopo). Richiudi per uscire.";
                note_ok_ = false;
                break;
            }
            quit_ = true;
            break;
        case SDL_EVENT_KEY_DOWN:
            switch (e.key.key) {
            case SDLK_UP: case SDLK_W: move(-1); break;
            case SDLK_DOWN: case SDLK_S: move(1); break;
            case SDLK_LEFT: case SDLK_A: change(-1); break;
            case SDLK_RIGHT: case SDLK_D: change(1); break;
            case SDLK_RETURN: case SDLK_SPACE: case SDLK_KP_ENTER: if (!e.key.repeat) activate(); break;
            case SDLK_ESCAPE: case SDLK_BACKSPACE: if (!e.key.repeat) back(); break;
            case SDLK_T: if (!e.key.repeat) toggle_theme(); break;
            case SDLK_F11: SDL_SetWindowFullscreen(window_, !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)); break;
            default: break;
            }
            break;
        case SDL_EVENT_GAMEPAD_ADDED: SDL_OpenGamepad(e.gdevice.which); refresh(); break;
        case SDL_EVENT_GAMEPAD_REMOVED: refresh(); break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: move(-1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: move(1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: change(-1); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: change(1); break;
            case SDL_GAMEPAD_BUTTON_SOUTH: case SDL_GAMEPAD_BUTTON_START: activate(); break;
            case SDL_GAMEPAD_BUTTON_EAST: case SDL_GAMEPAD_BUTTON_BACK: back(); break;
            default: break;
            }
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) stick_y_ = e.gaxis.value / 32767.0f;
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) stick_x_ = e.gaxis.value / 32767.0f;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (time_ > 0.25f && (e.motion.xrel != 0 || e.motion.yrel != 0)) mouse_moved_ = true;
            if (int i = item_at(e.motion.x, e.motion.y); i >= 0 && mouse_moved_) selected_ = i;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (e.button.button == SDL_BUTTON_LEFT) {
                if (int i = item_at(e.button.x, e.button.y); i >= 0) {
                    selected_ = i;
                    if (list_[i].chevrons && !list_[i].is_toggle) change(e.button.x < nav_val_mid_ ? -1 : 1);
                    else activate();
                } else if (point_in(e.button.x, e.button.y, theme_btn_)) {
                    toggle_theme();
                }
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button == 4) back();
            break;
        default: break;
        }
    }

    void update(float dt) {
        time_ += dt;
        const auto repeat = [&](float v, float& held, auto&& action) {
            if (std::fabs(v) < 0.5f) { held = 0; return; }
            if (held == 0 || held > 0.4f) { action(v > 0 ? 1 : -1); if (held > 0.4f) held = 0.28f; }
            held += dt;
        };
        repeat(stick_y_, held_y_, [&](int d) { move(d); });
        repeat(stick_x_, held_x_, [&](int d) { change(d); });
        selection_y_ = ease(selection_y_, float(selected_), dt, 18);
        fade_ = std::min(1.0f, fade_ + dt * 5.5f);

        if (game_.hProcess && WaitForSingleObject(game_.hProcess, 0) == WAIT_OBJECT_0) {
            DWORD code = 0;
            GetExitCodeProcess(game_.hProcess, &code);
            CloseHandle(game_.hProcess); CloseHandle(game_.hThread);
            game_ = {};
            exit_code_ = code;
            exit_reason_ = code ? exit_reason(code) : std::string();
            session_min_ = int((SDL_GetTicks() - started_) / 60000);
            if (direct_ && code == 0) { quit_ = true; return; }
            direct_ = false;
            SDL_ShowWindow(window_); SDL_RaiseWindow(window_);
            refresh();
        }
        poll_setup();
        std::string chosen;
        bool done = false;
        {
            std::lock_guard<std::mutex> lock(dialog_mutex_);
            chosen.swap(dialog_result_);
            std::swap(done, dialog_done_);
        }
        if (done && !chosen.empty()) {
            if (dialog_for_ >= kForBase) {
                if (dialog_for_ == kForBase) { in_base_ = chosen; in_dump_.clear(); }
                else if (dialog_for_ == kForUpdate) in_update_ = chosen;
                else if (dialog_for_ == kForKeys) in_keys_ = chosen;
                else if (dialog_for_ == kForDump) { in_dump_ = chosen; in_base_.clear(); }
                build_items();
            } else if (dialog_for_ == kForImport) {
                import_save(fs::u8path(chosen));
            } else if (dialog_for_ == kForMii) {
                load_mii_file(fs::u8path(chosen));
            } else if (dialog_for_ == kForDeploy) {
                deploy_build_to(fs::u8path(chosen));
            } else if (dialog_for_ == kForGame) {
                game_dir_ = fs::u8path(chosen);
                lini_.set("game", chosen);
                refresh();
                if (play_after_dialog_ && ready()) play();
            }
        }
        if (done) play_after_dialog_ = false;
    }

    void draw(SDL_Texture* target = nullptr) {
        int iw = 0, ih = 0;
        if (target) { float fw, fh; SDL_GetTextureSize(target, &fw, &fh); iw = int(fw); ih = int(fh); }
        else SDL_GetCurrentRenderOutputSize(r_, &iw, &ih);
        const float W = float(iw), H = float(ih);

        {
            const int n = int(list_.size()), vis = std::min(n, kVisible);
            if (selected_ < first_) first_ = selected_;
            if (selected_ >= first_ + vis) first_ = selected_ - vis + 1;
            first_ = std::max(0, std::min(first_, std::max(0, n - vis)));
        }

        const ThemePalette& pal = get_palette(dark_);
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, 12, 16, 26, 255);
        SDL_RenderClear(r_);

        draw_backdrop(W, H, pal);
        draw_header(W, H, pal);

        const float body_y = H * 0.145f, body_h = H * 0.705f;
        const float nav_x = W * 0.042f, nav_w = W * 0.480f;
        const float ins_x = W * 0.542f, ins_w = W * 0.416f;
        nav_rect_ = {nav_x, body_y, nav_w, body_h};

        // Left Card (Navigation / Action list)
        paint_.round_rect_border(nav_x, body_y, nav_w, body_h, H * 0.018f, 1.5f, pal.card_bg, pal.card_border);
        const float head_h = H * 0.068f;
        paint_.round_rect(nav_x + 2, body_y + 2, nav_w - 4, head_h, H * 0.015f, pal.card_alt_bg);
        paint_.rect(nav_x + 2, body_y + head_h - 1, nav_w - 4, 1.5f, pal.header_border);
        font_.draw(r_, nav_x + H * 0.026f, body_y + head_h * 0.65f, screen_title(), H * 0.026f, pal.accent, dark_);
        const std::string sub = screen_crumb();
        if (!sub.empty()) {
            const float spx = H * 0.019f;
            font_.draw(r_, nav_x + nav_w - H * 0.024f - font_.width(r_, sub, spx), body_y + head_h * 0.64f, sub, spx, pal.ink_dim, dark_);
        }

        // Items
        const int n = int(list_.size()), vis = std::min(n, kVisible);
        const float list_top = body_y + head_h + H * 0.018f;
        const float list_bot = body_y + body_h - H * 0.018f;
        const float step = (list_bot - list_top) / float(kVisible);
        row_top_ = list_top; row_step_ = step;
        const float pad_x = H * 0.024f;
        const float item_x = nav_x + pad_x * 0.7f, item_w = nav_w - pad_x * 1.4f - (n > kVisible ? H * 0.016f : 0.0f);
        nav_val_mid_ = item_x + item_w * 0.72f;

        if (n > 0) {
            const float hy = list_top + (selection_y_ - float(first_)) * step;
            paint_.round_rect_border(item_x, hy + 2.0f, item_w, step - 4.0f, H * 0.011f, 1.5f, pal.row_hover, pal.row_accent);
            paint_.round_rect(item_x + 3.0f, hy + step * 0.22f, H * 0.0055f, step * 0.56f, 2.5f, pal.row_accent);
        }

        const float lpx = H * 0.024f, vpx = H * 0.021f;
        for (int i = first_; i < n && i < first_ + kVisible; ++i) {
            const bool on = (i == selected_);
            const float ry = list_top + float(i - first_) * step;
            const float ty = ry + step * 0.63f;
            const Color lc = on ? pal.ink : pal.ink_dim;
            const float max_lw = list_[i].value.empty() && !list_[i].is_toggle ? item_w - pad_x * 1.5f : item_w * 0.56f;
            const std::string lbl = fit(list_[i].label, lpx, max_lw);
            font_.draw(r_, item_x + H * 0.020f, ty, lbl, lpx, lc, dark_);

            if (list_[i].is_toggle) {
                const float pw = H * 0.056f, ph = H * 0.029f;
                const float px_box = item_x + item_w - pw - H * 0.018f;
                const float py_box = ry + (step - ph) * 0.5f;
                paint_.pill(px_box, py_box, pw, ph, list_[i].toggle_on ? pal.pill_on : pal.pill_off);
                const float kr = ph * 0.38f;
                const float kx = list_[i].toggle_on ? (px_box + pw - ph * 0.5f) : (px_box + ph * 0.5f);
                paint_.circle(kx, py_box + ph * 0.5f, kr, pal.pill_knob);
                const char* txt = list_[i].toggle_on ? "ON" : "OFF";
                font_.draw(r_, px_box - font_.width(r_, txt, vpx * 0.85f) - H * 0.012f, ty, txt, vpx * 0.85f,
                           list_[i].toggle_on ? pal.good : pal.ink_muted, dark_);
            } else if (!list_[i].value.empty()) {
                const float chev_space = list_[i].chevrons ? H * 0.036f : 0.0f;
                const float max_vw = item_w * 0.40f - chev_space;
                const std::string val = fit(list_[i].value, vpx, max_vw);
                const float vw = font_.width(r_, val, vpx);
                const float vx = item_x + item_w - H * 0.018f - chev_space * 0.5f - vw;
                Color vc = value_color(list_[i].value, pal, on);
                font_.draw(r_, vx, ty, val, vpx, vc, dark_);
                if (list_[i].chevrons && on) {
                    const float cy = ry + step * 0.5f;
                    paint_.chevron(vx - H * 0.014f, cy, H * 0.015f, -1, 2.0f, pal.accent);
                    paint_.chevron(vx + vw + H * 0.014f, cy, H * 0.015f, 1, 2.0f, pal.accent);
                }
            }
        }

        if (n > kVisible) {
            const float sb_x = nav_x + nav_w - H * 0.015f, sb_y = list_top, sb_h = list_bot - list_top;
            paint_.pill(sb_x, sb_y, 5.0f, sb_h, {pal.ink_muted.r, pal.ink_muted.g, pal.ink_muted.b, 0.25f});
            const float th = std::max(H * 0.04f, sb_h * float(kVisible) / float(n));
            const float ty = sb_y + (sb_h - th) * float(first_) / float(std::max(1, n - kVisible));
            paint_.pill(sb_x, ty, 5.0f, th, pal.accent);
        }

        // Right Card (Contextual Inspector)
        paint_.round_rect_border(ins_x, body_y, ins_w, body_h, H * 0.018f, 1.5f, pal.card_bg, pal.card_border);
        draw_inspector(ins_x, body_y, ins_w, body_h, W, H, pal);

        draw_footer(W, H, pal);
    }

private:
    enum { kPlay, kGame, kMods, kSaves, kSettings, kOnline, kControls, kMore, kQuit };
    enum { kForGame, kForImport, kForMii, kForDeploy, kForBase, kForUpdate, kForKeys, kForDump };

    struct ModScan {
        std::vector<ModInfo> mods;
        std::vector<ConflictEntry> conflicts;
        int enabled_count = 0;
    };

    fs::path active_save_dir() const { return !g_override_save.empty() ? g_override_save : (g_userdata / "save"); }

    std::string screen_title() const {
        switch (screen_) {
        case Screen::kMain: return "MENU PRINCIPALE";
        case Screen::kMods: return "MOD MANAGER";
        case Screen::kSaves: return "ISOLA & SALVATAGGI";
        case Screen::kMii: return "IMPORTA MII";
        case Screen::kMiiExport: return "ESPORTA MII";
        case Screen::kSettings: return "IMPOSTAZIONI GIOCO";
        case Screen::kOnline: return "ONLINE & CO-OP";
        case Screen::kControls: return "CONTROLLI";
        case Screen::kMore: return "STRUMENTI & ALTRO";
        case Screen::kInstall: return "INSTALLAZIONE GIOCO";
        }
        return "";
    }

    std::string screen_crumb() const {
        switch (screen_) {
        case Screen::kMain: return "Home";
        case Screen::kMods: return "Invio: Attiva/Disattiva · ←/→: Priorità";
        case Screen::kSaves: return "Profilo: " + active_profile_;
        case Screen::kMii: return "Scegli destinazione · Esc: Indietro";
        case Screen::kMiiExport: return "Salva .ltd + .charinfo";
        case Screen::kSettings: return "graphics.ini · ←/→ cambia";
        case Screen::kOnline: return "SU v1 UDP + Parsec Co-op";
        case Screen::kControls: return "Esc: Indietro";
        case Screen::kMore: return "Utility & Build Deploy";
        case Screen::kInstall: return "Setup";
        }
        return "";
    }

    Color value_color(const std::string& raw, const ThemePalette& pal, bool on) const {
        if (raw.rfind("Pronto", 0) == 0 || raw.rfind("Attivo", 0) == 0 || raw.rfind("ON", 0) == 0 ||
            raw.rfind("Trovato", 0) == 0 || raw.rfind("Salvata", 0) == 0 || raw.rfind("In esecuzione", 0) == 0)
            return pal.good;
        if (raw.rfind("Premi ancora", 0) == 0 || raw.rfind("Scegli", 0) == 0 || raw.rfind("Solo", 0) == 0 ||
            raw.rfind("Conflitt", 0) == 0)
            return pal.gold;
        if (raw.rfind("Non ", 0) == 0 || raw.rfind("OFF", 0) == 0 || raw.rfind("Errore", 0) == 0 ||
            raw.rfind("Cartella errata", 0) == 0)
            return pal.bad;
        return on ? pal.ink : pal.ink_dim;
    }

    void toggle_theme() {
        dark_ = !dark_;
        gfx_.set("menu_theme", dark_ ? "dark" : "light");
        build_items();
    }

    void scan_mods() {
        mod_scan_ = {};
        if (!is_dir(g_mods_dir)) return;
        std::map<std::string, ModInfo> found;
        std::error_code ec;
        for (const auto& d : fs::directory_iterator(g_mods_dir, ec)) {
            if (!d.is_directory(ec)) continue;
            const std::string fn = d.path().filename().u8string();
            if (fn.empty() || fn[0] == '.') continue;
            ModInfo m;
            m.folder = fn;
            fs::path rf = d.path() / "romfs";
            if (is_dir(rf)) {
                for (auto it = fs::recursive_directory_iterator(rf, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                    if (!it->is_regular_file(ec)) continue;
                    m.romfs_files++;
                    std::string rel = fs::relative(it->path(), rf, ec).generic_u8string();
                    std::transform(rel.begin(), rel.end(), rel.begin(), [](unsigned char c) { return char(std::tolower(c)); });
                    m.rel_paths.push_back(rel);
                }
            }
            for (const char* sub : {"exefs", "patches"}) {
                if (is_dir(d.path() / sub)) {
                    for (auto it = fs::recursive_directory_iterator(d.path() / sub, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
                        if (it->is_regular_file(ec)) m.exefs_files++;
                }
            }
            found[fn] = std::move(m);
        }

        std::set<std::string> seen;
        if (FILE* f = _wfopen(g_mods_txt.wstring().c_str(), L"rb")) {
            char buf[512];
            while (fgets(buf, sizeof buf, f)) {
                std::string s = buf;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
                const size_t a = s.find_first_not_of(" \t");
                if (a == std::string::npos) continue;
                s = s.substr(a);
                bool en = true;
                if (s[0] == '#' || s[0] == ';') {
                    en = false;
                    s = s.substr(1);
                    const size_t b = s.find_first_not_of(" \t");
                    if (b == std::string::npos) continue;
                    s = s.substr(b);
                }
                auto it = found.find(s);
                if (it != found.end() && seen.insert(s).second) {
                    it->second.enabled = en;
                    mod_scan_.mods.push_back(it->second);
                }
            }
            fclose(f);
        }
        for (const auto& kv : found) {
            if (seen.insert(kv.first).second) mod_scan_.mods.push_back(kv.second);
        }

        std::map<std::string, std::vector<std::string>> owners;
        for (const ModInfo& m : mod_scan_.mods) {
            if (!m.enabled) continue;
            mod_scan_.enabled_count++;
            for (const std::string& p : m.rel_paths) owners[p].push_back(m.folder);
        }
        for (const auto& kv : owners) {
            if (kv.second.size() >= 2) {
                mod_scan_.conflicts.push_back({kv.first, kv.second.back(), kv.second});
                if (mod_scan_.conflicts.size() >= 24) break;
            }
        }
    }

    void save_mods_txt() {
        std::error_code ec;
        fs::create_directories(g_mods_txt.parent_path(), ec);
        FILE* f = _wfopen(g_mods_txt.wstring().c_str(), L"wb");
        if (!f) return;
        fputs("# Ordine di caricamento mod (riga piu' in basso = priorita' RomFS piu' alta; '# ' = disattivata)\r\n", f);
        for (const ModInfo& m : mod_scan_.mods) {
            fprintf(f, "%s%s\r\n", m.enabled ? "" : "# ", m.folder.c_str());
        }
        fclose(f);
        scan_mods();
        build_items();
    }

    void scan_profiles() {
        profiles_.clear();
        active_profile_ = lini_.get("active_profile", "Principale");
        if (active_profile_.empty()) active_profile_ = "Principale";
        profiles_.push_back(active_profile_);
        if (std::find(profiles_.begin(), profiles_.end(), "Principale") == profiles_.end())
            profiles_.insert(profiles_.begin(), "Principale");
        std::error_code ec;
        if (is_dir(g_profiles_dir)) {
            for (const auto& d : fs::directory_iterator(g_profiles_dir, ec)) {
                if (!d.is_directory(ec)) continue;
                const std::string nm = d.path().filename().u8string();
                if (std::find(profiles_.begin(), profiles_.end(), nm) == profiles_.end()) profiles_.push_back(nm);
            }
        }
    }

    void switch_profile(const std::string& next) {
        if (next == active_profile_) return;
        if (game_running() || game_process_running()) {
            note_ = "Chiudi il gioco prima di cambiare profilo isola."; note_ok_ = false; return;
        }
        std::error_code ec;
        fs::create_directories(g_profiles_dir, ec);
        if (is_dir(g_userdata)) {
            backup_now("prima_cambio_profilo");
            const fs::path cur_dst = g_profiles_dir / fs::u8path(active_profile_);
            fs::remove_all(cur_dst, ec);
            copy_contents(g_userdata, cur_dst);
            fs::remove_all(g_userdata, ec);
        }
        const fs::path nxt_src = g_profiles_dir / fs::u8path(next);
        if (is_dir(nxt_src)) copy_contents(nxt_src, g_userdata);
        else fs::create_directories(g_userdata / "save", ec);
        active_profile_ = next;
        lini_.set("active_profile", active_profile_);
        note_ = "Profilo isola attivo: " + active_profile_;
        note_ok_ = true;
        refresh();
    }

    void create_new_profile() {
        if (game_running() || game_process_running()) {
            note_ = "Chiudi il gioco prima di creare un nuovo profilo."; note_ok_ = false; return;
        }
        int idx = int(profiles_.size()) + 1;
        std::string nm;
        do { nm = "Isola_" + std::to_string(idx++); }
        while (std::find(profiles_.begin(), profiles_.end(), nm) != profiles_.end());
        switch_profile(nm);
        note_ = "Nuovo profilo \"" + nm + "\" creato (isola vuota pronta).";
        note_ok_ = true;
    }

    std::string option_value(const Option& o) const {
        std::string v = o.key == std::string("size") ? gfx_.get("width", "1280") + "x" + gfx_.get("height", "720") : gfx_.get(o.key, o.def);
        for (const Choice& c : o.choices) if (!_stricmp(c.value, v.c_str())) return c.label;
        return v;
    }

    int preset_current() const {
        const std::string r = gfx_.get("resolution_scale", "1.0");
        const std::string a = gfx_.get("anisotropic_filtering", "game");
        const std::string s = gfx_.get("sharpness", "off");
        const std::string x = gfx_.get("fxaa", "off");
        const std::string f = gfx_.get("frame_rate", "60");
        const std::string fm = gfx_.get("fast_menus", "off");
        if (r == "1.0" && (a == "game" || a == "auto" || a == "1") && s == "off" && x == "off" && f == "30" && fm == "off") return 1;
        if (r == "1.0" && a == "8" && s == "low" && x == "on" && f == "60") return 2;
        if (r == "2.0" && a == "16" && s == "medium" && x == "on" && f == "60") return 3;
        if (r == "1.0" && a == "4" && s == "off" && x == "off" && f == "60" && fm == "on") return 4;
        return 0;
    }

    void apply_preset(int p) {
        if (p == 1) {
            gfx_.set("resolution_scale", "1.0"); gfx_.set("anisotropic_filtering", "game");
            gfx_.set("sharpness", "off"); gfx_.set("fxaa", "off"); gfx_.set("frame_rate", "30"); gfx_.set("fast_menus", "off");
        } else if (p == 2) {
            gfx_.set("resolution_scale", "1.0"); gfx_.set("anisotropic_filtering", "8");
            gfx_.set("sharpness", "low"); gfx_.set("fxaa", "on"); gfx_.set("frame_rate", "60");
        } else if (p == 3) {
            gfx_.set("resolution_scale", "2.0"); gfx_.set("anisotropic_filtering", "16");
            gfx_.set("sharpness", "medium"); gfx_.set("fxaa", "on"); gfx_.set("frame_rate", "60");
        } else if (p == 4) {
            gfx_.set("resolution_scale", "1.0"); gfx_.set("anisotropic_filtering", "4");
            gfx_.set("sharpness", "off"); gfx_.set("fxaa", "off"); gfx_.set("frame_rate", "60"); gfx_.set("fast_menus", "on");
        }
        build_items();
    }

    void build_items() {
        gfx_.load(g_ini);
        list_.clear();
        switch (screen_) {
        case Screen::kMain:
            list_ = {
                {"GIOCA", game_running() ? "In esecuzione" : outdated() ? "Aggiorna prima" : ready() ? "Pronto" : "Installa"},
                {"CARTELLA GIOCO", !installed() ? "Non installato" : game_ok() ? "v" + game_version() : "Scegli..."},
                {"MOD MANAGER", std::to_string(mod_scan_.enabled_count) + " / " + std::to_string(mod_scan_.mods.size()) + " attive"},
                {"ISOLA & SALVATAGGI", save_size_ ? active_profile_ + " · " + save_when_ : active_profile_ + " (nuova)"},
                {"IMPOSTAZIONI", preset_name(preset_current())},
                {"ONLINE & CO-OP", relay_.running() ? "Relay ON" : gfx_.get("online_mode", "off") == "off" ? "Locale / Off" : gfx_.get("online_mode", "off")},
                {"CONTROLLI", pad_name_.empty() ? "Tastiera" : pad_name_},
                {"ALTRO & DEPLOY", "Utility"},
                {"ESCI", ""},
            };
            break;
        case Screen::kMods:
            for (const ModInfo& m : mod_scan_.mods) {
                std::string meta = std::to_string(m.romfs_files) + " file";
                list_.push_back({m.folder, meta, "Invio: on/off · ←/→: priorità", true, true, m.enabled});
            }
            list_.push_back({"APRI CARTELLA MOD", is_dir(g_mods_dir) ? "build\\mods" : "Crea cartella"});
            list_.push_back({"AGGIORNA LISTA", ""});
            list_.push_back({"INDIETRO", ""});
            break;
        case Screen::kSaves: {
            list_.push_back({"PROFILO ISOLA ATTIVO", active_profile_, "←/→ cambia profilo", true});
            list_.push_back({"NUOVO PROFILO ISOLA", "Crea isola separata", ""});
            const bool ab = lini_.get("auto_backup", "on") != "off";
            list_.push_back({"BACKUP AUTO PRE-AVVIO", "", "Backup rotante fino a 10 copie prima di giocare", true, true, ab});
            list_.push_back({"ESEGUI BACKUP ORA", save_size_ ? "Salva copia" : "Nessun dato"});
            list_.push_back({"IMPORTA SALVATAGGIO", "Scegli cartella"});
            list_.push_back({"IMPORTA MII (FILE / QR)", ".ltd .charinfo .ffsd .mnms PNG"});
            list_.push_back({"INCOLLA CODICE MII STUDIO", "Dagli appunti (URL o hex)"});
            list_.push_back({"ESPORTA MII RESIDENTE", "Esporta in .ltd + .charinfo"});
            for (size_t i = 0; i < backups_.size() && i < 3; ++i) {
                fs::file_time_type t{};
                dir_size(backups_[i], &t);
                list_.push_back({"RIPRISTINA BACKUP " + std::to_string(i + 1), armed_ == int(list_.size()) ? "Premi ancora" : when(t)});
            }
            list_.push_back({"APRI CARTELLA SALVATAGGI", ""});
            list_.push_back({"INDIETRO", ""});
            break;
        }
        case Screen::kMii:
            if (has_temp_slot_) {
                list_.push_back({"[SLOT TEMP] Mii in creazione", armed_ == 0 ? "Premi ancora per inserire" : "Consigliato (sicuro)"});
            }
            for (const auto& r : mii_slots_) {
                const int idx = int(list_.size());
                list_.push_back({"Slot " + std::to_string(r.first + 1) + " · " + r.second, armed_ == idx ? "Premi ancora per sostituire" : "Sostituisci"});
            }
            list_.push_back({"INDIETRO", ""});
            break;
        case Screen::kMiiExport:
            for (const auto& r : mii_slots_) {
                list_.push_back({"Slot " + std::to_string(r.first + 1) + " · " + r.second, "Esporta (.ltd + .charinfo)"});
            }
            list_.push_back({"APRI CARTELLA ESPORTAZIONI", ""});
            list_.push_back({"INDIETRO", ""});
            break;
        case Screen::kSettings:
            list_.push_back({"Preset grafico", preset_name(preset_current()), "Configurazione consigliata rapida", true});
            for (const Option& o : options()) {
                const std::string val = option_value(o);
                list_.push_back({o.label, o.is_toggle ? "" : val, o.desc, true, o.is_toggle, o.is_toggle && gfx_.get(o.key, o.def) == "on"});
            }
            list_.push_back({"INDIETRO", ""});
            break;
        case Screen::kOnline: {
            const std::string mode = gfx_.get("online_mode", "off");
            const std::string code = gfx_.get("online_join", "");
            const std::string srv = gfx_.get("online_server", "127.0.0.1:39500");
            const bool cop = gfx_.get("copilot", "off") == "on";
            list_.push_back({"Modalità gioco online", online_mode_label(mode), "←/→ cambia modalità di connessione", true});
            list_.push_back({"Codice stanza da unire", code.empty() ? "Copia negli appunti e premi Invio" : code, "Stanza ospitata da un amico (XXXXX-XXXXX)"});
            list_.push_back({"Server Relay (IP:Porta)", srv, "←/→ scorri IP locali/VPN · Invio: incolla", true});
            list_.push_back({"Server Relay UDP integrato", "", "Avvia tools\\relay_server.py sulla porta 39500", true, true, relay_.running()});
            list_.push_back({"Co-op Co-pilot (2° pad su P1)", "", "Unisce controller 2+ al Giocatore 1 (Parsec)", true, true, cop});
            list_.push_back({"AGGIORNA INDIRIZZI RETE", std::to_string(ifaces_.size()) + " interfacce"});
            list_.push_back({"INDIETRO", ""});
            break;
        }
        case Screen::kControls:
            list_ = {
                {"CONTROLLER RILEVATO", pad_name_.empty() ? "Nessuno collegato" : pad_name_},
                {"MODIFICA CONTROLLERS.INI", "Apri nel Blocco Note"},
                {"INDIETRO", ""},
            };
            break;
        case Screen::kMore: {
            char mb[32];
            const long long cache = is_dir(g_cache) ? dir_size(g_cache, nullptr) : 0;
            snprintf(mb, sizeof mb, "%.0f MB", cache / 1048576.0);
            list_ = {
                {"APRI CARTELLA LOG", ""},
                {"MODIFICA GRAPHICS.INI", ""},
                {"SVUOTA CACHE SHADER", armed_ == 2 ? "Premi ancora" : mb},
                {"DISTRIBUISCI BUILD IN CARTELLA...", "Copia sicura con backup automatico"},
                {"APRI CARTELLA REPOSITORY", ""},
                {"INDIETRO", ""},
            };
            break;
        }
        case Screen::kInstall: {
            const auto name = [](const std::string& p, const char* none, bool found) {
                if (p.empty()) return std::string(none);
                return std::string(found ? "Trovato: " : "Scelto: ") + fs::u8path(p).filename().u8string();
            };
            if (setup_ == Setup::kBootstrap || setup_ == Setup::kScan) list_ = {{"PREPARAZIONE IN CORSO", "Un momento..."}, {"INDIETRO", ""}};
            else if (setup_ == Setup::kInstall) list_ = {{"INTERROMPI INSTALLAZIONE", armed_ == 0 ? "Premi ancora" : "Potrai riprendere dopo"}};
            else if (setup_ == Setup::kFailed) list_ = {{"RIPROVA", ""}, {"APRI LOG INSTALLAZIONE", ""}, {"INDIETRO", ""}};
            else if (!in_dump_.empty())
                list_ = {{"CARTELLA DUMP", name(in_dump_, "", in_auto_dump_)}, {"USA FILE GIOCO (.NSP/.XCI)", "Scegli..."}, {"AVVIA INSTALLAZIONE", install_time()}, {"INDIETRO", ""}};
            else {
                const bool ok = !in_base_.empty() && !in_keys_.empty();
                list_ = {{"GIOCO BASE", name(in_base_, "Scegli...", in_auto_base_)}, {"AGGIORNAMENTO 1.0.4", name(in_update_, "Opzionale...", in_auto_update_)},
                         {"PROD.KEYS", name(in_keys_, "Scegli...", in_auto_keys_)}, {"OPPURE CARTELLA DUMP", "Scegli..."},
                         {"AVVIA INSTALLAZIONE", ok ? install_time() : "Scegli prima gioco e keys"}, {"INDIETRO", ""}};
            }
            break;
        }
        }
        if (selected_ >= int(list_.size())) selected_ = std::max(0, int(list_.size()) - 1);
    }

    static std::string preset_name(int p) {
        static const char* const kNames[5] = {"Personalizzato", "Originale Switch", "HD Bilanciato", "Ultra 4K", "Massima Fluidità"};
        return (p >= 0 && p < 5) ? kNames[p] : kNames[0];
    }

    static std::string online_mode_label(const std::string& m) {
        if (m == "lan") return "Rete Locale (LAN / VPN)";
        if (m == "host") return "Ospita stanza (Host)";
        if (m == "join") return "Unisciti con codice";
        if (m == "lobby") return "Server Relay dedicato";
        return "Disattivato";
    }

    void refresh() {
        std::string g = lini_.get("game", "");
        game_dir_ = g.empty() ? g_build / "dump" : fs::path(g);
        fs::file_time_type newest{};
        save_size_ = is_dir(g_userdata) ? dir_size(g_userdata, &newest) : 0;
        save_when_ = save_size_ ? when(newest) : "";
        backups_.clear();
        std::error_code e;
        for (auto& d : fs::directory_iterator(g_saves, e))
            if (d.is_directory() && d.path().filename().string().rfind("backup_", 0) == 0) backups_.push_back(d.path());
        std::sort(backups_.rbegin(), backups_.rend());
        shaders_ = 0;
        if (FILE* f = _wfopen((g_cache / "pairs.txt").wstring().c_str(), L"rb")) {
            int c; while ((c = fgetc(f)) != EOF) shaders_ += (c == '\n');
            fclose(f);
        }
        pad_name_.clear();
        int n = 0;
        if (SDL_JoystickID* ids = SDL_GetGamepads(&n)) {
            if (n > 0) if (const char* nm = SDL_GetGamepadNameForID(ids[0])) pad_name_ = nm;
            SDL_free(ids);
        }
        residents_count_ = int(ltd::residents(active_save_dir()).size());
        scan_mods();
        scan_profiles();
        ifaces_ = detect_ipv4();
        build_items();
    }

    void go(Screen s) { screen_ = s; selected_ = 0; selection_y_ = 0; first_ = 0; fade_ = 0; armed_ = -1; build_items(); }
    void move(int d) {
        if (list_.empty()) return;
        const int n = int(list_.size());
        selected_ = (selected_ + d + n) % n;
        if (armed_ >= 0) { armed_ = -1; build_items(); }
    }
    void back() {
        if (screen_ == Screen::kInstall && setup_ == Setup::kInstall) return;
        if (screen_ == Screen::kInstall) { child_.stop(); setup_ = Setup::kIdle; }
        if (screen_ == Screen::kMii || screen_ == Screen::kMiiExport) go(Screen::kSaves);
        else if (screen_ != Screen::kMain) go(Screen::kMain);
    }

    void change(int d) {
        if (screen_ == Screen::kMods && selected_ < int(mod_scan_.mods.size())) {
            const int dst = selected_ - d;  // right=higher priority (index - 1? or lower in list = higher RomFS win -> keep intuitive: Up in list = move earlier, Down = move later)
            // Let Left move up (index - 1), Right move down (index + 1)
            const int to = selected_ + d;
            if (to >= 0 && to < int(mod_scan_.mods.size())) {
                std::swap(mod_scan_.mods[selected_], mod_scan_.mods[to]);
                selected_ = to;
                save_mods_txt();
            }
            return;
        }
        if (screen_ == Screen::kSaves && selected_ == 0 && !profiles_.empty()) {
            auto it = std::find(profiles_.begin(), profiles_.end(), active_profile_);
            int idx = it == profiles_.end() ? 0 : int(it - profiles_.begin());
            idx = (idx + d + int(profiles_.size())) % int(profiles_.size());
            switch_profile(profiles_[idx]);
            return;
        }
        if (screen_ == Screen::kSaves && selected_ == 2) {
            const bool ab = lini_.get("auto_backup", "on") != "off";
            lini_.set("auto_backup", ab ? "off" : "on");
            build_items();
            return;
        }
        if (screen_ == Screen::kOnline) {
            if (selected_ == 0) {
                static const char* const kModes[] = {"off", "lan", "host", "join", "lobby"};
                const std::string cur = gfx_.get("online_mode", "off");
                int i = 0; while (i < 5 && cur != kModes[i]) i++;
                gfx_.set("online_mode", kModes[(i == 5 ? 0 : i + d + 5) % 5]);
                build_items();
            } else if (selected_ == 2) {
                std::vector<std::string> cands = {"127.0.0.1:39500"};
                for (const auto& ifc : ifaces_) cands.push_back(ifc.ip + ":39500");
                const std::string cur = gfx_.get("online_server", "127.0.0.1:39500");
                auto it = std::find(cands.begin(), cands.end(), cur);
                int idx = it == cands.end() ? 0 : int(it - cands.begin());
                idx = (idx + d + int(cands.size())) % int(cands.size());
                gfx_.set("online_server", cands[idx]);
                build_items();
            } else if (selected_ == 4) {
                const bool cop = gfx_.get("copilot", "off") == "on";
                gfx_.set("copilot", cop ? "off" : "on");
                build_items();
            }
            return;
        }
        if (screen_ != Screen::kSettings) return;
        if (selected_ == 0) {
            const int cur = preset_current();
            const int next = cur == 0 ? (d > 0 ? 1 : 4) : 1 + ((cur - 1 + d + 4) % 4);
            apply_preset(next);
            return;
        }
        const int opt_i = selected_ - 1;
        if (opt_i < 0 || opt_i >= int(options().size())) return;
        const Option& o = options()[opt_i];
        const std::string cur = o.key == std::string("size") ? gfx_.get("width", "1280") + "x" + gfx_.get("height", "720") : gfx_.get(o.key, o.def);
        int i = 0;
        const int n = int(o.choices.size());
        while (i < n && _stricmp(o.choices[i].value, cur.c_str())) i++;
        i = i == n ? 0 : (i + d + n) % n;
        if (o.key == std::string("size")) {
            const std::string v = o.choices[i].value;
            gfx_.set("width", v.substr(0, v.find('x')));
            gfx_.set("height", v.substr(v.find('x') + 1));
        } else {
            gfx_.set(o.key, o.choices[i].value);
            if (o.key == std::string("menu_theme")) dark_ = (std::string(o.choices[i].value) == "dark");
        }
        build_items();
    }

    void activate() {
        const int i = selected_;
        switch (screen_) {
        case Screen::kMain:
            if (i == kPlay) play();
            else if (i == kGame && !installed() && can_install()) start_setup();
            else if (i == kGame) choose_game();
            else if (i == kMods) { scan_mods(); go(Screen::kMods); }
            else if (i == kSaves) go(Screen::kSaves);
            else if (i == kSettings) go(Screen::kSettings);
            else if (i == kOnline) { ifaces_ = detect_ipv4(); go(Screen::kOnline); }
            else if (i == kControls) go(Screen::kControls);
            else if (i == kMore) go(Screen::kMore);
            else if (i == kQuit) quit_ = true;
            break;
        case Screen::kMods:
            if (i < int(mod_scan_.mods.size())) {
                mod_scan_.mods[i].enabled = !mod_scan_.mods[i].enabled;
                save_mods_txt();
            } else if (i == int(mod_scan_.mods.size())) {
                std::error_code ec; fs::create_directories(g_mods_dir, ec); open_path(g_mods_dir);
            } else if (i == int(mod_scan_.mods.size()) + 1) {
                scan_mods(); build_items();
                note_ = "Lista mod aggiornata."; note_ok_ = true;
            } else back();
            break;
        case Screen::kSaves: {
            const int nb = int(std::min<size_t>(backups_.size(), 3));
            if (i == 0) switch_profile(profiles_[(std::find(profiles_.begin(), profiles_.end(), active_profile_) - profiles_.begin() + 1) % profiles_.size()]);
            else if (i == 1) create_new_profile();
            else if (i == 2) change(1);
            else if (i == 3) {
                note_ = backup_now("") ? "Backup manuale salvato in build\\saves." : "Nessun salvataggio presente.";
                note_ok_ = save_size_ > 0; refresh();
            } else if (i == 4) choose_folder(kForImport, "");
            else if (i == 5) choose_mii_file();
            else if (i == 6) paste_mii_studio();
            else if (i == 7) open_mii_export();
            else if (i < 8 + nb) {
                if (armed_ != i) { armed_ = i; build_items(); break; }
                armed_ = -1;
                restore(backups_[i - 8]);
            } else if (i == 8 + nb) {
                std::error_code ec; fs::create_directories(g_userdata, ec); open_path(g_userdata);
            } else back();
            break;
        }
        case Screen::kMii: {
            const int back_i = int(list_.size()) - 1;
            if (i >= back_i) { go(Screen::kSaves); break; }
            if (armed_ != i) { armed_ = i; build_items(); break; }
            armed_ = -1;
            if (has_temp_slot_ && i == 0) import_mii(-1, "Slot Temporaneo");
            else {
                const int ri = has_temp_slot_ ? (i - 1) : i;
                if (ri >= 0 && ri < int(mii_slots_.size()))
                    import_mii(mii_slots_[ri].first, mii_slots_[ri].second);
            }
            break;
        }
        case Screen::kMiiExport:
            if (i < int(mii_slots_.size())) export_mii_slot(mii_slots_[i].first, mii_slots_[i].second);
            else if (i == int(mii_slots_.size())) { std::error_code ec; fs::create_directories(g_exports_dir, ec); open_path(g_exports_dir); }
            else go(Screen::kSaves);
            break;
        case Screen::kSettings:
            if (i == int(list_.size()) - 1) back();
            else change(1);
            break;
        case Screen::kOnline:
            if (i == 0 || i == 4) change(1);
            else if (i == 1) paste_room_code();
            else if (i == 2) paste_relay_server();
            else if (i == 3) toggle_relay();
            else if (i == 5) { ifaces_ = detect_ipv4(); build_items(); note_ = "Interfacce di rete aggiornate."; note_ok_ = true; }
            else back();
            break;
        case Screen::kControls:
            if (i == 1) {
                if (!is_file(g_pads_ini)) {
                    std::error_code e; fs::create_directories(g_pads_ini.parent_path(), e);
                    if (FILE* f = _wfopen(g_pads_ini.wstring().c_str(), L"wb")) { fputs(g_default_ini, f); fclose(f); }
                }
                edit_text_file(g_pads_ini);
            } else if (i == 2) back();
            break;
        case Screen::kMore:
            if (i == 0) { std::error_code e; fs::create_directories(g_build / "logs", e); open_path(g_build / "logs"); }
            else if (i == 1) edit_text_file(g_ini);
            else if (i == 2) {
                if (armed_ != 2) { armed_ = 2; build_items(); break; }
                armed_ = -1;
                note_ = recycle(g_cache) ? "Cache shader spostata nel Cestino." : "Cache shader già vuota.";
                note_ok_ = true; refresh();
            } else if (i == 3) choose_folder(kForDeploy, "");
            else if (i == 4) open_path(g_repo);
            else back();
            break;
        case Screen::kInstall:
            if (setup_ == Setup::kInstall) {
                if (armed_ != 0) { armed_ = 0; build_items(); break; }
                child_.stop(); setup_ = Setup::kIdle; go(Screen::kMain);
                note_ = "Installazione messa in pausa. Premi GIOCA per continuare.";
                break;
            }
            if (setup_ == Setup::kBootstrap || setup_ == Setup::kScan) { if (i == 1) back(); break; }
            if (setup_ == Setup::kFailed) {
                if (i == 0) start_setup();
                else if (i == 1) open_path(install_log());
                else back();
                break;
            }
            if (!in_dump_.empty()) {
                if (i == 0) choose_folder(kForDump, in_dump_);
                else if (i == 1) { in_dump_.clear(); build_items(); }
                else if (i == 2) start_install();
                else back();
                break;
            }
            if (i == 0) choose_file(kForBase, "Tomodachi Life (gioco base)", "nsp;nsz;xci;xcz");
            else if (i == 1) choose_file(kForUpdate, "Aggiornamento 1.0.4", "nsp;nsz");
            else if (i == 2) choose_file(kForKeys, "prod.keys Switch", "keys");
            else if (i == 3) choose_folder(kForDump, "");
            else if (i == 4) { if (!in_base_.empty() && !in_keys_.empty()) start_install(); }
            else back();
            break;
        }
    }

    void toggle_relay() {
        if (relay_.running()) {
            stop_relay();
            note_ = "Server Relay UDP fermato."; note_ok_ = true;
            build_items();
            return;
        }
        const fs::path py = python();
        if (!is_file(py) || !is_file(g_relay_py)) {
            note_ = "Python o tools\\relay_server.py non trovati."; note_ok_ = false; return;
        }
        const std::wstring cmd = q(py) + L" -u " + q(g_relay_py) + L" --port 39500 --verbose";
        if (!relay_.start(cmd, g_repo, g_build / "logs" / "relay_server.log")) {
            note_ = "Impossibile avviare il Server Relay."; note_ok_ = false; return;
        }
        gfx_.set("online_mode", "lobby");
        if (gfx_.get("online_server", "").empty()) gfx_.set("online_server", "127.0.0.1:39500");
        note_ = "Server Relay SU v1 attivo su porta UDP 39500!";
        note_ok_ = true;
        build_items();
    }

    void stop_relay() { if (relay_.started()) relay_.stop(); }

    void paste_room_code() {
        char* clip = SDL_GetClipboardText();
        std::string code;
        for (const char* p = clip ? clip : ""; *p && code.size() < 11; p++) {
            const char ch = (char)toupper((unsigned char)*p);
            if (isalnum((unsigned char)ch)) { if (code.size() == 5) code += '-'; code += ch; }
        }
        SDL_free(clip);
        note_ok_ = code.size() == 11;
        if (!note_ok_) { note_ = "Nessun codice stanza negli appunti (formato XXXXX-XXXXX)."; build_items(); return; }
        gfx_.set("online_join", code);
        gfx_.set("online_mode", "join");
        note_ = "Codice stanza " + code + " salvato! Modalità impostata su Unisciti.";
        build_items();
    }

    void paste_relay_server() {
        char* clip = SDL_GetClipboardText();
        std::string s = clip ? clip : "";
        SDL_free(clip);
        while (!s.empty() && isspace((unsigned char)s.front())) s.erase(s.begin());
        while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
        if (s.empty() || s.size() > 64 || s.find(' ') != std::string::npos) {
            note_ = "Copia prima un indirizzo IP:Porta (es. 100.64.1.2:39500) o usa ←/→."; note_ok_ = false; return;
        }
        if (s.find(':') == std::string::npos) s += ":39500";
        gfx_.set("online_server", s);
        gfx_.set("online_mode", "lobby");
        note_ = "Server Relay impostato su " + s; note_ok_ = true;
        build_items();
    }

    void deploy_build_to(const fs::path& dst_root) {
        note_ok_ = false;
        std::error_code ec;
        if (fs::equivalent(dst_root, g_repo, ec) || fs::equivalent(dst_root, g_build, ec)) {
            note_ = "Scegli una cartella di destinazione diversa da questo repository."; return;
        }
        fs::path target_work = is_dir(dst_root / "build" / "work") ? (dst_root / "build" / "work") : is_dir(dst_root / "work") ? (dst_root / "work") : dst_root;
        fs::path target_repo = (target_work == dst_root / "build" / "work") ? dst_root : (is_dir(dst_root / "scripts") ? dst_root : dst_root);
        const fs::path bkp_dir = dst_root / ("_backup_deploy_" + timestamp_now());

        const std::pair<fs::path, fs::path> files[] = {
            {g_exe, target_work / "tomodachi_native.exe"},
            {g_self, target_work / "TomodachiLauncher.exe"},
            {g_mii_helper_py, target_repo / "scripts" / "mii_import_helper.py"},
            {g_relay_py, target_repo / "tools" / "relay_server.py"},
            {g_repo / "recomplauncher.json", target_repo / "recomplauncher.json"},
        };
        int copied = 0;
        for (const auto& kv : files) {
            if (!is_file(kv.first)) continue;
            if (is_file(kv.second)) {
                fs::path bkp_file = bkp_dir / fs::relative(kv.second, dst_root, ec);
                fs::create_directories(bkp_file.parent_path(), ec);
                fs::copy_file(kv.second, bkp_file, fs::copy_options::overwrite_existing, ec);
            }
            fs::create_directories(kv.second.parent_path(), ec);
            if (fs::copy_file(kv.first, kv.second, fs::copy_options::overwrite_existing, ec)) copied++;
        }
        note_ok_ = copied > 0;
        note_ = note_ok_ ? ("Distribuiti " + std::to_string(copied) + " file in " + dst_root.u8string() + " (backup creato).") : "Nessun file copiato nella cartella scelta.";
    }

    bool backup_now(const std::string& tag) {
        if (!is_dir(g_userdata)) return false;
        const std::string nm = "backup_" + timestamp_now() + (tag.empty() ? "" : "_" + tag);
        return copy_contents(g_userdata, g_saves / nm);
    }

    void rotate_auto_backups() {
        std::vector<fs::path> autos;
        std::error_code ec;
        for (const auto& d : fs::directory_iterator(g_saves, ec)) {
            const std::string fn = d.path().filename().string();
            if (d.is_directory(ec) && fn.rfind("backup_", 0) == 0 && fn.size() > 5 && fn.compare(fn.size() - 5, 5, "_auto") == 0)
                autos.push_back(d.path());
        }
        std::sort(autos.rbegin(), autos.rend());
        for (size_t i = 10; i < autos.size(); ++i) fs::remove_all(autos[i], ec);
    }

    void restore(const fs::path& from) {
        bool ok = !is_dir(g_userdata) || backup_now("prima_ripristino");
        if (ok) { recycle(g_userdata); ok = copy_contents(from, g_userdata); }
        note_ = ok ? "Salvataggio ripristinato (vecchio salvataggio salvato nei backup)." : "Ripristino fallito.";
        note_ok_ = ok; refresh();
    }

    static fs::path find_save(const fs::path& dir, int depth = 3) {
        if (is_file(dir / "Map.sav") && is_file(dir / "Mii.sav") && is_file(dir / "Player.sav")) return dir;
        fs::path best; fs::file_time_type best_t{}; std::error_code e;
        if (depth > 0)
            for (auto& d : fs::directory_iterator(dir, e))
                if (d.is_directory(e))
                    if (fs::path f = find_save(d.path(), depth - 1); !f.empty()) {
                        const auto t = fs::last_write_time(f / "Mii.sav", e);
                        if (best.empty() || t > best_t) { best = f; best_t = t; }
                    }
        return best;
    }

    static bool game_process_running() {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32W pe{}; pe.dwSize = sizeof pe; bool found = false;
        if (snap != INVALID_HANDLE_VALUE && Process32FirstW(snap, &pe))
            do found = !_wcsicmp(pe.szExeFile, L"tomodachi_play.exe") || !_wcsicmp(pe.szExeFile, L"tomodachi_native.exe");
            while (!found && Process32NextW(snap, &pe));
        if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
        return found;
    }

    static void drop_pending_commit(const fs::path& ud) {
        std::error_code e;
        for (auto& d : fs::directory_iterator(ud, e)) {
            const std::string n = d.path().filename().string();
            if (n == "save.commit" || n.rfind("save.journal.", 0) == 0) fs::remove(d.path(), e);
        }
    }

    void import_save(const fs::path& dir) {
        note_ok_ = false;
        if (game_running() || game_process_running()) { note_ = "Chiudi il gioco prima di importare un salvataggio."; return; }
        const fs::path from = find_save(dir);
        if (from.empty()) { note_ = "Cartella non valida: servono Map.sav, Mii.sav e Player.sav."; return; }
        bool ok = !is_dir(g_userdata / "save") || backup_now("prima_import");
        std::error_code e;
        if (ok) {
            fs::create_directories(g_userdata / "save", e);
            drop_pending_commit(g_userdata);
            for (const char* n : {"Map.sav", "Mii.sav", "Player.sav"})
                ok = ok && fs::copy_file(from / n, g_userdata / "save" / n, fs::copy_options::overwrite_existing, e);
            std::vector<fs::path> old, add;
            for (auto& d : fs::directory_iterator(g_userdata / "save", e)) if (d.is_directory(e)) old.push_back(d.path());
            for (auto& d : fs::directory_iterator(from, e)) if (d.is_directory(e)) add.push_back(d.path());
            for (auto& d : old) if (ok) { fs::remove_all(d, e); ok = !e; }
            for (auto& d : add) if (ok) ok = copy_contents(d, g_userdata / "save" / d.filename());
        }
        note_ = ok ? "Salvataggio importato! Copia di sicurezza nei backup." : "Importazione salvataggio fallita.";
        note_ok_ = ok; refresh();
    }

    void choose_mii_file() {
        dialog_for_ = kForMii;
        static const SDL_DialogFileFilter filters[] = {
            {"Tutti i Mii (.ltd, .charinfo, .ffsd, .mnms, QR PNG/JPG)", "ltd;charinfo;ffsd;cfsd;mnms;txt;png;jpg;jpeg;bmp;webp"},
        };
        SDL_ShowOpenFileDialog(
            [](void* self, const char* const* list, int) {
                auto* l = static_cast<Launcher*>(self);
                std::lock_guard<std::mutex> lock(l->dialog_mutex_);
                l->dialog_result_ = list && list[0] ? list[0] : "";
                l->dialog_done_ = true;
            },
            this, window_, filters, 1, nullptr, false);
    }

    void load_mii_file(const fs::path& file) {
        note_ok_ = false;
        const std::string err = ltd::load_any(file, ltd_, mii_preview_, python(), g_mii_helper_py);
        if (!err.empty()) { note_ = err; build_items(); return; }
        ltd_path_ = file;
        prepare_mii_screen();
    }

    void paste_mii_studio() {
        note_ok_ = false;
        char* clip = SDL_GetClipboardText();
        const std::string s = clip ? clip : "";
        SDL_free(clip);
        const std::string err = ltd::load_studio_text(s, ltd_, mii_preview_, "Mii Studio");
        if (!err.empty()) { note_ = err; build_items(); return; }
        ltd_path_.clear();
        prepare_mii_screen();
    }

    void prepare_mii_screen() {
        const fs::path sv = active_save_dir();
        mii_slots_ = ltd::residents(sv);
        empty_slots_ = ltd::empty_slots(sv);
        has_temp_slot_ = ltd::has_temp_slot(sv);
        if (mii_slots_.empty() && !has_temp_slot_) {
            note_ = "Nessuna isola salvata su cui importare: avvia il gioco e salva almeno una volta.";
            build_items();
            return;
        }
        note_ok_ = true;
        note_ = "Seleziona lo slot per \"" + mii_preview_.name + "\" (" + mii_preview_.source_format + ").";
        go(Screen::kMii);
    }

    void import_mii(int slot, const std::string& old_name) {
        note_ok_ = false;
        if (game_running() || game_process_running()) { note_ = "Chiudi il gioco prima di importare un Mii."; return; }
        const fs::path sv = active_save_dir();
        if (is_dir(g_userdata) && !backup_now("prima_mii")) { note_ = "Backup fallito: nessuna modifica applicata."; return; }
        drop_pending_commit(g_userdata);
        const std::string err = (slot < 0)
            ? ltd::import_temp(sv, ltd_, ltd_path_)
            : ltd::import(sv, slot, ltd_, ltd_path_);
        note_ok_ = err.empty();
        if (note_ok_) {
            note_ = (slot < 0) ? (mii_preview_.name + " inserito nello Slot Temporaneo (Creatore Mii)!")
                               : (mii_preview_.name + " importato al posto di " + old_name + "!");
        } else note_ = err;
        mii_slots_ = ltd::residents(sv);
        empty_slots_ = ltd::empty_slots(sv);
        refresh();
    }

    void open_mii_export() {
        const fs::path sv = active_save_dir();
        mii_slots_ = ltd::residents(sv);
        if (mii_slots_.empty()) { note_ = "Nessun residente da esportare nel salvataggio."; note_ok_ = false; return; }
        go(Screen::kMiiExport);
    }

    void export_mii_slot(int slot, const std::string& name) {
        std::string safe = name;
        for (char& c : safe) if (strchr("\\/:*?\"<>|", c)) c = '_';
        if (safe.empty()) safe = "Mii_" + std::to_string(slot + 1);
        const fs::path out_ltd = g_exports_dir / fs::u8path(safe + ".ltd");
        const fs::path out_ci = g_exports_dir / fs::u8path(safe + ".charinfo");
        const fs::path sv = active_save_dir();
        const std::string e1 = ltd::export_ltd(sv, slot, out_ltd);
        const std::string e2 = ltd::export_charinfo(sv, slot, out_ci);
        note_ok_ = e1.empty() && e2.empty();
        note_ = note_ok_ ? ("Esportati " + safe + ".ltd e .charinfo in build\\exports\\miis") : (e1.empty() ? e2 : e1);
    }

    void choose_game(bool then_play = false) { play_after_dialog_ = then_play; choose_folder(kForGame, game_dir_.string()); }
    void choose_folder(int purpose, const std::string& def) {
        dialog_for_ = purpose;
        SDL_ShowOpenFolderDialog(
            [](void* self, const char* const* list, int) {
                auto* l = static_cast<Launcher*>(self);
                std::lock_guard<std::mutex> lock(l->dialog_mutex_);
                l->dialog_result_ = list && list[0] ? list[0] : "";
                l->dialog_done_ = true;
            },
            this, window_, def.empty() ? nullptr : def.c_str(), false);
    }
    void choose_file(int purpose, const char* what, const char* patterns) {
        dialog_for_ = purpose;
        static SDL_DialogFileFilter filter;
        filter = {what, patterns};
        SDL_ShowOpenFileDialog(
            [](void* self, const char* const* list, int) {
                auto* l = static_cast<Launcher*>(self);
                std::lock_guard<std::mutex> lock(l->dialog_mutex_);
                l->dialog_result_ = list && list[0] ? list[0] : "";
                l->dialog_done_ = true;
            },
            this, window_, &filter, 1, nullptr, false);
    }

    /* ------------------------------------------------------------------ INSTALL */
    bool can_install() const { return is_file(g_repo / "scripts" / "install.py"); }
    fs::path python() const {
        if (is_file(g_repo / "deps" / "python" / "python.exe")) return g_repo / "deps" / "python" / "python.exe";
        std::string p;
        if (FILE* f = _wfopen((g_build / "python_path.txt").wstring().c_str(), L"rb")) { char b[1024]; if (fgets(b, sizeof b, f)) p = b; fclose(f); }
        while (!p.empty() && (p.back() == '\n' || p.back() == '\r' || p.back() == ' ')) p.pop_back();
        return p.empty() ? fs::path() : fs::u8path(p);
    }
    static std::wstring q(const fs::path& p) { const std::wstring w = p.wstring(); return L"\"" + w + (!w.empty() && w.back() == L'\\' ? L"\\" : L"") + L"\""; }
    fs::path install_log() const { return g_build / "logs" / "launcher_install.log"; }
    void start_setup() {
        go(Screen::kInstall); fail_.clear(); hint_.clear(); last_line_.clear(); quit_armed_ = false;
        SetEnvironmentVariableA("PYTHONIOENCODING", "utf-8"); SetEnvironmentVariableA("PYTHONUNBUFFERED", "1"); SetEnvironmentVariableA("PYTHONUTF8", "1");
        if (python().empty() || !boot::python_ok(python())) start_bootstrap(); else start_scan();
    }
    void start_bootstrap() {
        setup_ = Setup::kBootstrap;
        if (!child_.start(q(g_self) + L" --bootstrap", g_repo, install_log())) setup_failed("Impossibile avviare bootstrap.", g_self.u8string());
        build_items();
    }
    void start_scan() {
        setup_ = Setup::kScan; scan_out_.clear();
        if (!child_.start(q(python()) + L" -u " + q(g_repo / "scripts" / "find_inputs.py") + L" --json", g_repo, install_log()))
            setup_failed("Impossibile avviare Python.", python().u8string());
        build_items();
    }
    void scan_done() {
        const Json r = parse_json(scan_out_), &best = r["best"];
        in_base_ = best["base"].str(); in_update_ = best["update"].str(); in_keys_ = best["prod_keys"].str();
        in_firmware_ = best["firmware"].str(); in_dump_ = best["dump"].str();
        in_auto_base_ = !in_base_.empty(); in_auto_update_ = !in_update_.empty(); in_auto_keys_ = !in_keys_.empty(); in_auto_dump_ = !in_dump_.empty();
        setup_ = Setup::kReady; selected_ = 0;
        if (!auto_dump_.empty()) { in_dump_ = auto_dump_; in_base_.clear(); start_install(); return; }
        build_items();
    }
    void start_install() {
        std::wstring cmd = q(python()) + L" -u " + q(g_repo / "scripts" / "install.py") + L" --no-gui --progress-json";
        if (!in_dump_.empty()) cmd += L" --dump " + q(fs::u8path(in_dump_));
        else {
            if (!in_base_.empty()) cmd += L" --base " + q(fs::u8path(in_base_));
            if (!in_update_.empty()) cmd += L" --update " + q(fs::u8path(in_update_));
            if (!in_keys_.empty()) cmd += L" --keys " + q(fs::u8path(in_keys_));
        }
        if (!in_firmware_.empty()) cmd += L" --firmware " + q(fs::u8path(in_firmware_));
        steps_.clear(); step_ = -1; step_done_ = step_total_ = 0; last_line_.clear(); fail_.clear(); hint_.clear();
        setup_ = Setup::kInstall; armed_ = -1;
        if (!child_.start(cmd, g_repo, install_log())) setup_failed("Impossibile avviare install.py.", python().u8string());
        build_items();
    }
    void setup_failed(const std::string& why, const std::string& hint) {
        setup_ = Setup::kFailed; fail_ = why; hint_ = hint;
        if (!auto_dump_.empty()) { auto_result_ = 1; quit_ = true; }
        selected_ = 0; build_items();
    }
    void setup_line(const std::string& l) {
        if (setup_ == Setup::kScan) { scan_out_ += l; scan_out_ += '\n'; return; }
        if (setup_ == Setup::kInstall && l.rfind("##ssbu ", 0) == 0) { install_event(parse_json(l.substr(7))); return; }
        const size_t a = l.find_first_not_of(" \t");
        if (a != std::string::npos) last_line_ = l.substr(a);
    }
    void install_event(const Json& j) {
        const std::string ev = j["ev"].str();
        if (ev == "plan") { steps_.clear(); for (const Json& s : j["steps"].a) steps_.push_back({s["id"].str(), s["title"].str(), std::max(1.0, s["est_s"].n), 0}); }
        else if (ev == "step") {
            int k = 0; while (k < int(steps_.size()) && steps_[k].id != j["id"].str()) k++;
            if (k == int(steps_.size())) steps_.push_back({j["id"].str(), j["id"].str(), 1, 0});
            if (j["state"].str() == "start") { steps_[k].state = 1; step_ = k; step_t0_ = SDL_GetTicks(); step_done_ = step_total_ = 0; }
            else { steps_[k].state = 2; if (j["state"].str() == "fail" && fail_.empty()) fail_ = j["msg"].str(); }
        } else if (ev == "progress") { step_done_ = j["done"].n; step_total_ = j["total"].n; }
        else if (ev == "error") { fail_ = j["msg"].str(); hint_ = j["hint"].str(); }
        else if (ev == "done" && !j["ok"].b && fail_.empty()) fail_ = j["msg"].str();
    }
    void install_progress(double& frac, double& left) const {
        double total = 0, done = 0;
        for (const Step& s : steps_) total += s.est;
        for (int k = 0; k < int(steps_.size()); k++) {
            if (steps_[k].state == 2) done += steps_[k].est;
            else if (k == step_) {
                const double el = (SDL_GetTicks() - step_t0_) / 1000.0;
                done += steps_[k].est * std::min(1.0, step_total_ > 0 ? step_done_ / step_total_ : std::min(0.95, el / steps_[k].est));
            }
        }
        frac = total > 0 ? std::min(1.0, done / total) : 0; left = std::max(0.0, total - done);
    }
    void poll_setup() {
        if (!child_.started()) return;
        for (const std::string& l : child_.take_lines()) setup_line(l);
        if (child_.running()) return;
        const int code = child_.finish();
        for (const std::string& l : child_.take_lines()) setup_line(l);
        if (setup_ == Setup::kBootstrap) { if (code == 0 && is_file(python())) start_scan(); else setup_failed("Bootstrap Python fallito.", last_line_); }
        else if (setup_ == Setup::kScan) { if (code == 0) scan_done(); else setup_failed("Ricerca file di gioco fallita.", last_line_); }
        else if (setup_ == Setup::kInstall) {
            if (code == 0 && installed()) {
                setup_ = Setup::kIdle; logo_ = load_image(r_, g_work / "title-logo.png"); background_ = load_image(r_, g_work / "launcher-background.jpg");
                refresh(); go(Screen::kMain); note_ = "Installazione completata! Premi GIOCA.";
                if (!auto_dump_.empty()) { auto_result_ = 0; quit_ = true; }
            } else setup_failed(fail_.empty() ? "Installazione interrotta." : fail_, hint_.empty() ? last_line_ : hint_);
        }
    }

    /* ------------------------------------------------------------------ PLAY */
    void play() {
        if (game_running()) return;
        launch_error_.clear();
        if (!installed() || outdated()) {
            if (can_install()) start_setup();
            else ShellExecuteW(nullptr, L"open", kReleases, nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        if (!game_ok()) { choose_game(true); return; }
        if (lini_.get("auto_backup", "on") != "off" && is_dir(g_userdata)) {
            if (backup_now("auto")) rotate_auto_backups();
        }
        if (!CopyFileW(g_exe.wstring().c_str(), g_play_exe.wstring().c_str(), FALSE) && !is_file(g_play_exe)) {
            launch_error_ = "impossibile copiare tomodachi_native.exe"; return;
        }
        SetEnvironmentVariableW(L"SSBU_ROMFS", (game_dir_ / "romfs").wstring().c_str());
        SetEnvironmentVariableA("SSBU_ERROR_DIALOG", "0");
        SetEnvironmentVariableA("SSBU_OS_CONSOLE_CORES", "1");
        SetEnvironmentVariableA("SSBU_KEYBOARD_PLAYER", "1");
        SetEnvironmentVariableA("SSBU_SHOW", "1");
        if (!GetEnvironmentVariableA("SSBU_HITCH", nullptr, 0)) SetEnvironmentVariableA("SSBU_HITCH", "300");

        const std::string nm = "play_" + timestamp_now();
        const fs::path logs = g_build / "logs";
        std::error_code mk; fs::create_directories(logs, mk);
        SetEnvironmentVariableW(L"SSBU_REC", (logs / (nm + ".rec")).wstring().c_str());
        SetEnvironmentVariableW(L"SSBU_REPORT_DIR", logs.wstring().c_str());
        log_ = logs / (nm + ".log");
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE log = CreateFileW(log_.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        STARTUPINFOW si{}; si.cb = sizeof si;
        if (log != INVALID_HANDLE_VALUE) { si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = log; si.hStdError = log; si.hStdInput = GetStdHandle(STD_INPUT_HANDLE); }
        std::wstring cmd = L"\"" + g_play_exe.wstring() + L"\" \"" + main_elf().wstring() + L"\"";
        const BOOL ok = CreateProcessW(g_play_exe.wstring().c_str(), cmd.data(), nullptr, nullptr, log != INVALID_HANDLE_VALUE, CREATE_NO_WINDOW, nullptr, g_work.wstring().c_str(), &si, &game_);
        if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
        if (!ok) { game_ = {}; launch_error_ = "Errore Windows " + std::to_string(GetLastError()); return; }
        started_ = SDL_GetTicks(); exit_code_ = 0;
        SDL_HideWindow(window_);
    }

    std::string exit_reason(DWORD code) const {
        std::string text;
        if (FILE* f = _wfopen(log_.wstring().c_str(), L"rb")) {
            fseek(f, 0, SEEK_END); const long size = ftell(f), keep = std::min(size, 1L << 20);
            fseek(f, size - keep, SEEK_SET); text.resize(size_t(keep)); text.resize(fread(&text[0], 1, text.size(), f)); fclose(f);
        }
        if (text.find("(out of memory)") != std::string::npos || text.find("cannot allocate") != std::string::npos)
            return "Memoria esaurita: chiudi altri programmi o aumenta il file di paging.";
        if (code == 4) return "Il gioco è andato in crash: controlla la cartella build\\logs.";
        if (code == 1) return "Avvio interrotto o bloccato dall'antivirus (vedi build\\logs).";
        return "Dettagli salvati in build\\logs.";
    }

    bool exe_ok() const { return is_file(g_exe); }
    bool installed() const { return exe_ok() && is_file(g_work / "tomodachi_game.dll"); }
    bool outdated() const {
        std::string st, want;
        if (FILE* f = _wfopen((g_build / "install_state.json").wstring().c_str(), L"rb")) { char b[4096]; for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) st.append(b, n); fclose(f); }
        if (FILE* f = _wfopen((g_repo / "version.txt").wstring().c_str(), L"rb")) { char b[64] = ""; if (fgets(b, sizeof b, f)) want = b; fclose(f); }
        while (!want.empty() && strchr("\r\n \t", want.back())) want.pop_back();
        return !st.empty() && !want.empty() && can_install() && parse_json(st)["version"].str() != want;
    }
    std::string install_time() const { return installed() ? "Circa 20 min (agg.)" : "Circa 40 minuti"; }
    fs::path main_elf() const {
        fs::path p = game_dir_ / "exefs" / "main.elf", best;
        if (is_file(p) || !is_file(game_dir_ / "exefs" / "main")) return p;
        fs::file_time_type newest{}; std::error_code e;
        for (auto it = fs::directory_iterator(g_build / "binaries", e); !e && it != fs::directory_iterator(); it.increment(e)) {
            fs::path q = it->path() / "main.elf"; std::error_code e2;
            if (is_file(q) && (best.empty() || fs::last_write_time(q, e2) > newest)) { best = q; newest = fs::last_write_time(q, e2); }
        }
        return best.empty() ? p : best;
    }
    bool game_ok() const { return is_file(main_elf()) && is_dir(game_dir_ / "romfs"); }
    std::string game_version() const {
        unsigned char h[64], ph[56]; uint64_t phoff = 0, size = 0;
        FILE* f = _wfopen(main_elf().wstring().c_str(), L"rb");
        if (!f) return "";
        if (fread(h, 1, 64, f) == 64) {
            memcpy(&phoff, h + 0x20, 8);
            for (int i = 0, n = h[0x38] | h[0x39] << 8; i < n && !size; i++)
                if (!_fseeki64(f, (long long)(phoff + 56u * i), SEEK_SET) && fread(ph, 1, 56, f) == 56 && ph[0] == 1) memcpy(&size, ph + 32, 8);
        }
        fclose(f);
        return size == 0x25ce6a0 ? "1.0.0" : size == 0x256d250 ? "1.0.4" : "Sconosciuta";
    }
    bool ready() const { return installed() && game_ok(); }

    /* ------------------------------------------------------------------ Drawing helpers */
    static bool point_in(float x, float y, SDL_FRect r) { return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h; }

    int item_at(float x, float y) const {
        if (!point_in(x, y, nav_rect_)) return -1;
        for (int i = first_; i < int(list_.size()) && i < first_ + kVisible; ++i) {
            const float ry = row_top_ + float(i - first_) * row_step_;
            if (y >= ry && y < ry + row_step_) return i;
        }
        return -1;
    }

    std::string fit(const std::string& text, float px, float width) {
        if (width <= 8 || font_.width(r_, text, px) <= width) return text;
        std::string t = text;
        while (t.size() > 4 && font_.width(r_, t + "...", px) > width) t.pop_back();
        return t + "...";
    }

    void draw_backdrop(float W, float H, const ThemePalette& pal) {
        if (background_.texture) {
            const float zoom = 1.06f + 0.015f * std::sin(time_ * 0.07f);
            const float scale = std::max(W / background_.width, H / background_.height) * zoom;
            const float bw = background_.width * scale, bh = background_.height * scale;
            const float dx = (W - bw) * 0.5f + std::sin(time_ * 0.05f) * W * 0.01f, dy = (H - bh) * 0.5f;
            SDL_SetTextureColorModFloat(background_.texture, dark_ ? 0.58f : 0.96f, dark_ ? 0.62f : 0.96f, dark_ ? 0.72f : 0.98f);
            paint_.image(background_, {dx, dy, bw, bh});
            const Color wash = dark_ ? Color{0.05f, 0.08f, 0.14f, 0.70f} : Color{0.93f, 0.95f, 0.98f, 0.68f};
            paint_.rect(0, 0, W, H, wash);
            return;
        }
        paint_.rect(0, 0, W, H, pal.bg_top, pal.bg_top, pal.bg_bot, pal.bg_bot);
        paint_.circle(W * 0.84f, H * 0.18f, H * 0.085f, {pal.orb.r, pal.orb.g, pal.orb.b, 0.22f}, 36);
        paint_.circle(W * 0.84f, H * 0.18f, H * 0.055f, pal.orb, 32);
        paint_.rect(0, H * 0.58f, W, H * 0.42f, pal.ocean_top, pal.ocean_top, pal.ocean_bot, pal.ocean_bot);
        paint_.circle(W * 0.28f, H * 1.12f, H * 0.62f, pal.hill1, 48);
        paint_.circle(W * 0.78f, H * 1.16f, H * 0.66f, pal.hill2, 48);
    }

    void draw_header(float W, float H, const ThemePalette& pal) {
        const float hx = W * 0.042f, hy = H * 0.028f, hw = W * 0.916f, hh = H * 0.092f;
        paint_.round_rect_border(hx, hy, hw, hh, H * 0.018f, 1.5f, pal.header_bg, pal.header_border);

        float tx = hx + H * 0.025f;
        if (logo_.texture) {
            const float lh = hh * 0.78f, lw = lh * logo_.width / logo_.height;
            paint_.image(logo_, {tx, hy + (hh - lh) * 0.5f, lw, lh});
            tx += lw + H * 0.022f;
        } else {
            paint_.circle(tx + hh * 0.26f, hy + hh * 0.50f, hh * 0.26f, pal.accent, 28);
            tx += hh * 0.65f;
        }
        font_.draw(r_, tx, hy + hh * 0.48f, "TOMODACHI LIFE RECOMP", H * 0.032f, pal.ink, dark_);
        font_.draw(r_, tx, hy + hh * 0.78f, "Living the Dream · Edizione PC Italiana", H * 0.019f, pal.accent, dark_);

        // Right pills: Shaders, Theme, Profile
        const float pill_h = hh * 0.48f, py = hy + (hh - pill_h) * 0.5f, ppx = H * 0.018f;
        float rx = hx + hw - H * 0.024f;
        const auto draw_pill = [&](const std::string& label, Color fg, Color bg, bool clickable) -> SDL_FRect {
            const float pw = font_.width(r_, label, ppx) + H * 0.034f;
            rx -= pw;
            const SDL_FRect rc{rx, py, pw, pill_h};
            paint_.round_rect_border(rc.x, rc.y, rc.w, rc.h, pill_h * 0.5f, 1.2f, bg, pal.header_border);
            font_.draw(r_, rc.x + H * 0.017f, rc.y + pill_h * 0.65f, label, ppx, fg, dark_);
            rx -= H * 0.012f;
            (void)clickable;
            return rc;
        };

        theme_btn_ = draw_pill(dark_ ? "[T] Notte" : "[T] Giorno", pal.accent, pal.accent_soft, true);
        draw_pill("Isola: " + active_profile_, pal.ink, pal.badge_bg, false);
        if (installed()) {
            draw_pill(shaders_ > 0 ? "Shader pronti" : "Shader al volo", shaders_ > 0 ? pal.good : pal.gold, pal.badge_bg, false);
        }
    }

    void draw_kv(float x, float y, float w, const std::string& k, const std::string& v, float px, Color vc, const ThemePalette& pal) {
        font_.draw(r_, x, y, k, px, pal.ink_dim, dark_);
        const std::string fv = fit(v, px, w * 0.56f);
        font_.draw(r_, x + w - font_.width(r_, fv, px), y, fv, px, vc, dark_);
    }

    void draw_inspector(float ix, float iy, float iw, float ih, float W, float H, const ThemePalette& pal) {
        (void)W;
        const float head_h = H * 0.068f;
        paint_.round_rect(ix + 2, iy + 2, iw - 4, head_h, H * 0.015f, pal.card_alt_bg);
        paint_.rect(ix + 2, iy + head_h - 1, iw - 4, 1.5f, pal.header_border);

        const float x = ix + H * 0.026f, cw = iw - H * 0.052f, top = iy + head_h + H * 0.028f;
        const float px = H * 0.021f, hpx = H * 0.025f, line = H * 0.036f;

        if (screen_ == Screen::kMii) {
            font_.draw(r_, x, iy + head_h * 0.65f, "ANTEPRIMA MII", hpx, pal.accent, dark_);
            draw_mii_preview_card(x, top, cw, ih - head_h - H * 0.05f, H, pal);
            return;
        }
        if (screen_ == Screen::kControls) {
            font_.draw(r_, x, iy + head_h * 0.65f, "TASTIERA & SCORCIATOIE", hpx, pal.accent, dark_);
            const float step = (ih - head_h - H * 0.06f) / float(sizeof k_keys / sizeof k_keys[0]);
            for (int i = 0; i < int(sizeof k_keys / sizeof k_keys[0]); ++i) {
                draw_kv(x, top + i * step + H * 0.022f, cw, k_keys[i][0], k_keys[i][1], H * 0.020f, pal.ink, pal);
            }
            return;
        }
        if (screen_ == Screen::kMods) {
            font_.draw(r_, x, iy + head_h * 0.65f, "DETTAGLI MOD & CONFLITTI ROMFS", hpx, pal.accent, dark_);
            float y = top + H * 0.02f;
            if (selected_ < int(mod_scan_.mods.size())) {
                const ModInfo& m = mod_scan_.mods[selected_];
                font_.draw(r_, x, y, fit(m.folder, hpx, cw), hpx, pal.ink, dark_); y += line * 1.1f;
                draw_kv(x, y, cw, "Stato", m.enabled ? "Attiva" : "Disattivata", px, m.enabled ? pal.good : pal.bad, pal); y += line;
                draw_kv(x, y, cw, "Priorità ordine", "#" + std::to_string(selected_ + 1) + " su " + std::to_string(mod_scan_.mods.size()), px, pal.ink, pal); y += line;
                draw_kv(x, y, cw, "File RomFS", std::to_string(m.romfs_files), px, pal.ink, pal); y += line;
                draw_kv(x, y, cw, "Patch / ExeFS", std::to_string(m.exefs_files), px, pal.ink, pal); y += line * 1.3f;
            } else {
                font_.draw(r_, x, y, "Cartella mod: build\\mods", px, pal.ink, dark_); y += line;
                font_.draw(r_, x, y, "Salvataggio automatico in build\\config\\mods.txt.", px * 0.9f, pal.ink_dim, dark_); y += line * 1.4f;
            }
            paint_.round_rect_border(x, y, cw, ih - (y - iy) - H * 0.03f, H * 0.012f, 1.2f, pal.card_alt_bg, pal.header_border);
            float cy = y + H * 0.035f;
            const std::string ctitle = mod_scan_.conflicts.empty() ? "Nessun conflitto RomFS tra mod attive"
                                                                   : ("Conflitti RomFS rilevati: " + std::to_string(mod_scan_.conflicts.size()));
            font_.draw(r_, x + H * 0.018f, cy, ctitle, px, mod_scan_.conflicts.empty() ? pal.good : pal.gold, dark_);
            cy += line * 1.0f;
            for (size_t i = 0; i < mod_scan_.conflicts.size() && i < 6; ++i) {
                const auto& cf = mod_scan_.conflicts[i];
                font_.draw(r_, x + H * 0.018f, cy, fit(cf.rel_path, px * 0.85f, cw - H * 0.036f), px * 0.85f, pal.ink, dark_);
                cy += line * 0.72f;
                font_.draw(r_, x + H * 0.018f, cy, fit("Vince: " + cf.winner, px * 0.80f, cw - H * 0.036f), px * 0.80f, pal.accent, dark_);
                cy += line * 0.88f;
            }
            return;
        }
        if (screen_ == Screen::kOnline) {
            font_.draw(r_, x, iy + head_h * 0.65f, "RETE, VPN & CO-OP LOCALE", hpx, pal.accent, dark_);
            float y = top + H * 0.02f;
            draw_kv(x, y, cw, "Protocollo Relay", "SU v1 (UDP 39500)", px, pal.ink, pal); y += line;
            draw_kv(x, y, cw, "Stato Relay locale", relay_.running() ? "In esecuzione" : "Fermato", px, relay_.running() ? pal.good : pal.ink_dim, pal); y += line;
            draw_kv(x, y, cw, "Co-pilot Co-op", gfx_.get("copilot", "off") == "on" ? "Attivo (P2 -> P1)" : "Disattivato", px, pal.ink, pal); y += line * 1.25f;
            font_.draw(r_, x, y, "Indirizzi IPv4 rilevati su questo PC:", px, pal.accent, dark_); y += line * 0.9f;
            if (ifaces_.empty()) {
                font_.draw(r_, x, y, "Nessuna scheda attiva trovata (usa 127.0.0.1).", px * 0.9f, pal.ink_dim, dark_); y += line;
            } else {
                for (size_t i = 0; i < ifaces_.size() && i < 5; ++i) {
                    draw_kv(x, y, cw, ifaces_[i].tag, ifaces_[i].ip + ":39500", px * 0.92f, pal.ink, pal);
                    y += line * 0.85f;
                }
            }
            y += line * 0.4f;
            paint_.round_rect_border(x, y, cw, H * 0.19f, H * 0.012f, 1.2f, pal.card_alt_bg, pal.header_border);
            font_.draw(r_, x + H * 0.018f, y + H * 0.035f, "Come giocare a distanza con gli amici:", px * 0.92f, pal.gold, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.072f, "1. Scambio Mii / Piazza: usa Tailscale/Radmin + Relay 39500.", px * 0.84f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.105f, "2. Stanza Wi-Fi / LAN: scegli Host, poi incolla codice XXXXX.", px * 0.84f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.138f, "3. Co-op in 2 sull'isola: attiva Co-pilot + Parsec / Steam.", px * 0.84f, pal.ink_dim, dark_);
            return;
        }
        if (screen_ == Screen::kSaves) {
            font_.draw(r_, x, iy + head_h * 0.65f, "DETTAGLI ISOLA & PROFILI", hpx, pal.accent, dark_);
            float y = top + H * 0.02f;
            draw_kv(x, y, cw, "Profilo attivo", active_profile_, px, pal.ink, pal); y += line;
            draw_kv(x, y, cw, "Residenti sull'isola", std::to_string(residents_count_) + " / 70", px, pal.ink, pal); y += line;
            draw_kv(x, y, cw, "Backup automatici", lini_.get("auto_backup", "on") != "off" ? "Sì (max 10 rotanti)" : "No", px, pal.ink, pal); y += line;
            draw_kv(x, y, cw, "Backup disponibili", std::to_string(backups_.size()), px, pal.ink, pal); y += line * 1.25f;
            paint_.round_rect_border(x, y, cw, H * 0.25f, H * 0.012f, 1.2f, pal.card_alt_bg, pal.header_border);
            font_.draw(r_, x + H * 0.018f, y + H * 0.038f, "Formati Mii supportati:", px, pal.accent, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.076f, "· .ltd (ShareMii v1-v3 con eventuale face paint)", px * 0.86f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.110f, "· QR Code Nintendo 3DS / Wii U (PNG / JPG)", px * 0.86f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.144f, "· Switch .charinfo (88B) e 3DS .ffsd / .cfsd (96B)", px * 0.86f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.178f, "· Mii Studio (.mnms, URL o codice hex da 92/94 car.)", px * 0.86f, pal.ink_dim, dark_);
            font_.draw(r_, x + H * 0.018f, y + H * 0.214f, "Consiglio: usa lo Slot Temporaneo se disponibile!", px * 0.86f, pal.good, dark_);
            return;
        }
        if (screen_ == Screen::kSettings) {
            font_.draw(r_, x, iy + head_h * 0.65f, "GUIDA OPZIONE SELEZIONATA", hpx, pal.accent, dark_);
            float y = top + H * 0.02f;
            if (selected_ < int(list_.size())) {
                font_.draw(r_, x, y, list_[selected_].label, hpx, pal.ink, dark_); y += line * 1.1f;
                const std::string& hint = list_[selected_].hint;
                draw_wrapped(x, y, cw, hint.empty() ? "Modifica e salva automaticamente in build\\config\\graphics.ini." : hint, px * 0.95f, line * 0.85f, pal.ink_dim);
            }
            y = iy + ih * 0.56f;
            paint_.round_rect_border(x, y, cw, ih * 0.34f, H * 0.012f, 1.2f, pal.card_alt_bg, pal.header_border);
            font_.draw(r_, x + H * 0.018f, y + H * 0.036f, "Riepilogo profilo attivo:", px, pal.accent, dark_);
            draw_kv(x + H * 0.018f, y + H * 0.080f, cw - H * 0.036f, "Risoluzione", gfx_.get("resolution_scale", "1.0") + "×", px * 0.9f, pal.ink, pal);
            draw_kv(x + H * 0.018f, y + H * 0.118f, cw - H * 0.036f, "Anisotropico / FXAA", gfx_.get("anisotropic_filtering", "game") + " / " + gfx_.get("fxaa", "off"), px * 0.9f, pal.ink, pal);
            draw_kv(x + H * 0.018f, y + H * 0.156f, cw - H * 0.036f, "Nitidezza CAS", gfx_.get("sharpness", "off"), px * 0.9f, pal.ink, pal);
            draw_kv(x + H * 0.018f, y + H * 0.194f, cw - H * 0.036f, "Renderer", gfx_.get("renderer", "auto"), px * 0.9f, pal.ink, pal);
            return;
        }

        // Default Overview Dashboard (kMain, kMiiExport, kMore, kInstall)
        font_.draw(r_, x, iy + head_h * 0.65f, "PANORAMICA SISTEMA", hpx, pal.accent, dark_);
        float y = top + H * 0.02f;
        draw_kv(x, y, cw, "Profilo Isola", active_profile_, px, pal.ink, pal); y += line;
        draw_kv(x, y, cw, "Residenti", std::to_string(residents_count_) + " / 70", px, pal.ink, pal); y += line;
        draw_kv(x, y, cw, "Mod attive", std::to_string(mod_scan_.enabled_count) + (mod_scan_.conflicts.empty() ? "" : " (conflitti)"), px, mod_scan_.conflicts.empty() ? pal.ink : pal.gold, pal); y += line;
        draw_kv(x, y, cw, "Preset grafico", preset_name(preset_current()), px, pal.ink, pal); y += line;
        draw_kv(x, y, cw, "Controller", pad_name_.empty() ? "Tastiera" : pad_name_, px, pal.ink, pal); y += line;
        draw_kv(x, y, cw, "Online / Co-pilot", (relay_.running() ? "Relay ON" : gfx_.get("online_mode", "off")) + std::string(" · ") + (gfx_.get("copilot", "off") == "on" ? "Co-op ON" : "1P"), px, pal.ink, pal); y += line * 1.25f;

        paint_.round_rect_border(x, y, cw, H * 0.21f, H * 0.012f, 1.2f, pal.card_alt_bg, pal.header_border);
        font_.draw(r_, x + H * 0.018f, y + H * 0.038f, "Nota su FPS > 60 e Isole Grandi:", px * 0.95f, pal.gold, dark_);
        draw_wrapped(x + H * 0.018f, y + H * 0.075f, cw - H * 0.036f,
                     "Il motore di gioco sincronizza il tempo di gioco sugli impulsi a 60 Hz: 60 fps garantiscono la massima fluidità corretta; Tab/L3+R3 raddoppia o triplica la velocità.",
                     px * 0.82f, line * 0.72f, pal.ink_dim);
    }

    void draw_mii_preview_card(float x, float y, float w, float h, float H, const ThemePalette& pal) {
        const ltd::MiiPreview& mp = mii_preview_;
        const float cx = x + w * 0.5f, cy = y + H * 0.14f, r = H * 0.088f;
        const ltd::RGB skin = ltd::skin_rgb(mp.faceline_color);
        const ltd::RGB hair = ltd::common_color_rgb(mp.hair_color);
        const ltd::RGB eye = ltd::common_color_rgb(mp.eye_color);

        paint_.round_rect_border(x, y, w, h, H * 0.014f, 1.2f, pal.card_alt_bg, pal.header_border);
        // Hair backdrop + face circle
        paint_.circle(cx, cy - r * 0.16f, r * 1.06f, {hair.r, hair.g, hair.b, 1});
        paint_.circle(cx, cy + r * 0.06f, r * 0.86f, {skin.r, skin.g, skin.b, 1});
        paint_.round_rect(cx - r * 0.85f, cy - r * 0.92f, r * 1.70f, r * 0.52f, r * 0.35f, {hair.r, hair.g, hair.b, 1});
        // Eyes
        paint_.circle(cx - r * 0.30f, cy + r * 0.02f, r * 0.13f, {1, 1, 1, 1}, 16);
        paint_.circle(cx + r * 0.30f, cy + r * 0.02f, r * 0.13f, {1, 1, 1, 1}, 16);
        paint_.circle(cx - r * 0.30f, cy + r * 0.02f, r * 0.08f, {eye.r, eye.g, eye.b, 1}, 16);
        paint_.circle(cx + r * 0.30f, cy + r * 0.02f, r * 0.08f, {eye.r, eye.g, eye.b, 1}, 16);
        if (mp.glass_type > 0) {
            const ltd::RGB gl = ltd::common_color_rgb(mp.glass_color);
            const Color gc{gl.r, gl.g, gl.b, 0.9f};
            paint_.round_rect_border(cx - r * 0.52f, cy - r * 0.10f, r * 0.44f, r * 0.28f, 4, 2.5f, {0, 0, 0, 0}, gc);
            paint_.round_rect_border(cx + r * 0.08f, cy - r * 0.10f, r * 0.44f, r * 0.28f, 4, 2.5f, {0, 0, 0, 0}, gc);
            paint_.line(cx - r * 0.08f, cy + r * 0.02f, cx + r * 0.08f, cy + r * 0.02f, 2.5f, gc);
        }
        if (mp.mustache_type > 0 || mp.beard_type > 0) {
            paint_.pill(cx - r * 0.26f, cy + r * 0.32f, r * 0.52f, r * 0.12f, {hair.r, hair.g, hair.b, 0.85f});
        }
        paint_.pill(cx - r * 0.18f, cy + r * 0.44f, r * 0.36f, r * 0.08f, {0.65f, 0.24f, 0.24f, 0.9f});
        if (mp.mole_enable) paint_.circle(cx + r * 0.42f, cy + r * 0.30f, r * 0.055f, {0.15f, 0.10f, 0.08f, 1}, 12);

        const float px = H * 0.021f, line = H * 0.034f;
        float ty = cy + r + H * 0.045f;
        const float lx = x + H * 0.020f, lw = w - H * 0.040f;
        font_.draw(r_, cx - font_.width(r_, mp.name, H * 0.028f) * 0.5f, ty, mp.name, H * 0.028f, pal.ink, dark_);
        ty += line * 1.15f;
        draw_kv(lx, ty, lw, "Origine", mp.source_format, px, pal.accent, pal); ty += line;
        draw_kv(lx, ty, lw, "Genere", mp.gender == 1 ? "Femmina" : "Maschio", px, pal.ink, pal); ty += line;
        draw_kv(lx, ty, lw, "Altezza / Corp.", std::to_string(mp.height) + " / " + std::to_string(mp.build), px, pal.ink, pal); ty += line;
        draw_kv(lx, ty, lw, "Slot liberi isola", std::to_string(empty_slots_) + " / 70", px, pal.ink, pal); ty += line * 1.1f;
        draw_wrapped(lx, ty, lw, has_temp_slot_
            ? "Nota: gli slot liberi richiedono un appartamento creato dal gioco in Map.sav. Puoi iniettare senza rischi nello Slot Temporaneo o sostituire un residente."
            : "Scegli un residente da sostituire (salvataggio copiato nei backup prima di applicare).",
            px * 0.82f, line * 0.72f, pal.ink_dim);
    }

    void draw_wrapped(float x, float y, float w, const std::string& text, float px, float line_h, Color c) {
        std::string cur;
        size_t i = 0;
        while (i < text.size()) {
            size_t j = text.find(' ', i);
            if (j == std::string::npos) j = text.size();
            const std::string word = text.substr(i, j - i);
            const std::string cand = cur.empty() ? word : cur + " " + word;
            if (!cur.empty() && font_.width(r_, cand, px) > w) {
                font_.draw(r_, x, y, cur, px, c, dark_);
                y += line_h;
                cur = word;
            } else cur = cand;
            i = j + 1;
        }
        if (!cur.empty()) font_.draw(r_, x, y, cur, px, c, dark_);
    }

    void draw_footer(float W, float H, const ThemePalette& pal) {
        const float fx = W * 0.042f, fy = H * 0.870f, fw = W * 0.916f, fh = H * 0.095f;
        paint_.round_rect_border(fx, fy, fw, fh, H * 0.016f, 1.5f, pal.header_bg, pal.header_border);

        const float px = H * 0.024f, icon = px * 0.80f;
        const float ix = fx + H * 0.025f, tx = ix + icon + H * 0.018f;
        const float line_y = fy + fh * 0.45f, sub_y = fy + fh * 0.78f;

        std::string line, detail;
        Color c = pal.good;
        if (screen_ == Screen::kInstall) {
            if (setup_ == Setup::kInstall) {
                double frac = 0, left = 0; install_progress(frac, left);
                paint_.spinner(ix + icon * 0.5f, line_y - px * 0.35f, icon * 0.45f, 2.5f, time_, pal.accent);
                line = "Installazione in corso (" + std::to_string(int(frac * 100)) + "%) - " + (step_ >= 0 && step_ < int(steps_.size()) ? steps_[step_].title : "Avvio");
                detail = last_line_;
                paint_.round_rect(tx, fy + fh * 0.14f, fw * 0.55f, H * 0.012f, 4, pal.badge_bg);
                paint_.round_rect(tx, fy + fh * 0.14f, std::max(H * 0.012f, fw * 0.55f * float(frac)), H * 0.012f, 4, pal.accent);
            } else {
                line = fail_.empty() ? "Seleziona il file di gioco (.nsp/.xci) e prod.keys della tua Switch." : fail_;
                detail = hint_.empty() ? last_line_ : hint_;
                if (!fail_.empty()) { c = pal.bad; paint_.cross(ix, line_y - px * 0.7f, icon * 0.8f, 2.5f, c); }
                else paint_.check(ix, line_y - px * 0.75f, icon * 0.8f, 2.5f, c);
            }
        } else if (!note_.empty()) {
            c = note_ok_ ? pal.good : pal.bad;
            if (note_ok_) paint_.check(ix, line_y - px * 0.75f, icon * 0.8f, 2.5f, c);
            else paint_.cross(ix, line_y - px * 0.7f, icon * 0.8f, 2.5f, c);
            line = note_;
            detail = screen_crumb();
        } else if (game_running()) {
            paint_.spinner(ix + icon * 0.5f, line_y - px * 0.35f, icon * 0.45f, 2.5f, time_, pal.good);
            line = "Tomodachi Life è in esecuzione...";
            detail = "Premi F1 in gioco per menu rapido e tema Giorno/Notte.";
        } else if (exit_code_ != 0) {
            c = pal.bad; paint_.cross(ix, line_y - px * 0.7f, icon * 0.8f, 2.5f, c);
            char b[96]; snprintf(b, sizeof b, "Sessione chiusa con codice 0x%08lX", (unsigned long)exit_code_);
            line = b; detail = exit_reason_;
        } else if (ready()) {
            paint_.check(ix, line_y - px * 0.75f, icon * 0.8f, 2.5f, c);
            line = session_min_ >= 0 ? ("Pronto a giocare · Ultima sessione: " + std::to_string(session_min_) + " min.") : "Pronto a giocare!";
            detail = save_size_ ? ("Isola " + active_profile_ + " salvata il " + save_when_ + " · " + std::to_string(residents_count_) + " residenti")
                                : "Nessun salvataggio ancora: verrà creata una nuova isola.";
        } else {
            c = pal.gold; paint_.cross(ix, line_y - px * 0.7f, icon * 0.8f, 2.5f, c);
            line = "Seleziona la cartella del gioco (exefs\\ e romfs\\) oppure avvia l'installazione.";
            detail = game_dir_.u8string();
        }

        font_.draw(r_, tx, line_y, fit(line, px, fw * 0.68f), px, c, dark_);
        font_.draw(r_, tx, sub_y, fit(detail, H * 0.019f, fw * 0.68f), H * 0.019f, pal.ink_dim, dark_);

        const std::string ver = std::string("Versione ") + LAUNCHER_VERSION;
        const float vpx = H * 0.020f;
        font_.draw(r_, fx + fw - H * 0.025f - font_.width(r_, ver, vpx), sub_y, ver, vpx, pal.ink_muted, dark_);
    }

    SDL_Window* window_;
    SDL_Renderer* r_;
    Painter paint_;
    Font font_;
    Image logo_, background_;
    Ini gfx_, lini_;
    fs::path game_dir_, log_;
    std::vector<fs::path> backups_;
    std::vector<std::string> profiles_;
    std::string active_profile_ = "Principale";
    long long save_size_ = 0;
    std::string save_when_, pad_name_, launch_error_, note_;
    bool note_ok_ = true, dark_ = false;
    int shaders_ = 0, armed_ = -1, session_min_ = -1, residents_count_ = 0;
    Screen screen_ = Screen::kMain;
    std::vector<Item> list_;
    static constexpr int kVisible = 10;
    int selected_ = 0, first_ = 0;
    float selection_y_ = 0, fade_ = 0, time_ = 0, stick_x_ = 0, stick_y_ = 0, held_x_ = 0, held_y_ = 0;
    float row_top_ = 0, row_step_ = 40, nav_val_mid_ = 500;
    SDL_FRect nav_rect_{}, theme_btn_{};
    bool mouse_moved_ = false, quit_ = false, play_after_dialog_ = false;
    int dialog_for_ = 0;
    ltd::Bytes ltd_;
    fs::path ltd_path_;
    ltd::MiiPreview mii_preview_;
    std::vector<std::pair<int, std::string>> mii_slots_;
    int empty_slots_ = 0;
    bool has_temp_slot_ = false;
    ModScan mod_scan_;
    std::vector<NetIface> ifaces_;
    Child relay_;
    PROCESS_INFORMATION game_{};
    DWORD exit_code_ = 0;
    std::string exit_reason_;
    bool direct_ = false;
    Uint64 started_ = 0;
    std::mutex dialog_mutex_;
    std::string dialog_result_;
    bool dialog_done_ = false;

    enum class Setup { kIdle, kBootstrap, kScan, kReady, kInstall, kFailed };
    struct Step { std::string id, title; double est; int state; };
    Setup setup_ = Setup::kIdle;
    Child child_;
    std::string scan_out_, in_base_, in_update_, in_keys_, in_firmware_, in_dump_, last_line_, fail_, hint_, auto_dump_;
    bool in_auto_base_ = false, in_auto_update_ = false, in_auto_keys_ = false, in_auto_dump_ = false, quit_armed_ = false;
    std::vector<Step> steps_;
    int step_ = -1, auto_result_ = 1;
    double step_done_ = 0, step_total_ = 0;
    Uint64 step_t0_ = 0;
};

void set_icon(SDL_Window* win) {
    int w = 0, h = 0, n = 0;
    const fs::path candidates[] = {g_work / "title-logo.png", g_repo / "launcher" / "app_icon.png"};
    for (const auto& path : candidates) {
        FILE* f = _wfopen(path.wstring().c_str(), L"rb");
        stbi_uc* px = f ? stbi_load_from_file(f, &w, &h, &n, 4) : nullptr;
        if (f) fclose(f);
        if (px) {
            if (SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4)) { SDL_SetWindowIcon(win, s); SDL_DestroySurface(s); }
            stbi_image_free(px);
            return;
        }
    }
    const int S = 64;
    SDL_Surface* s = SDL_CreateSurface(S, S, SDL_PIXELFORMAT_RGBA32);
    if (!s) return;
    Uint32* p = (Uint32*)s->pixels;
    for (int y = 0; y < S; y++)
        for (int x = 0; x < S; x++) {
            const float ax = std::fabs(x - S / 2 + 0.5f), ay = std::fabs(y - S / 2 + 0.5f);
            const float qx = std::max(ax - 16.0f, 0.0f), qy = std::max(ay - 16.0f, 0.0f);
            const float d = std::sqrt(qx * qx + qy * qy) - 12.0f;
            Uint8 r = 0, g = 0, b = 0, a = 0;
            if (d < 0.0f) { r = 28; g = 172; b = 188; a = 255; }
            if (d >= -3.0f && d < 0.0f) { r = 255; g = 198; b = 72; }
            if ((ax < 4.5f && ay < 16.0f) || (ay < 4.5f && ax < 16.0f)) { r = 255; g = 214; b = 92; a = 255; }
            p[y * S + x] = Uint32(r) | Uint32(g) << 8 | Uint32(b) << 16 | Uint32(a) << 24;
        }
    SDL_SetWindowIcon(win, s);
    SDL_DestroySurface(s);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "--bootstrap")) { paths_init(); return boot::bootstrap(); }
    if (argc > 7 && !strcmp(argv[1], "--shortcut")) return boot::make_shortcut(argv + 2);
    paths_init();

    const char* shot = nullptr;
    std::string shot_screen, theme_override;
    const char* import_dir = nullptr;
    const char* import_mii = nullptr; int import_slot = -1;
    const char* auto_dump = nullptr;
    bool play_now = false;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) {
            shot = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') shot_screen = argv[++i];
        } else if (!strcmp(argv[i], "--theme") && i + 1 < argc) {
            theme_override = argv[++i];
        } else if (!strcmp(argv[i], "--save-dir") && i + 1 < argc) {
            g_override_save = fs::u8path(argv[++i]);
        } else if (!strcmp(argv[i], "--import") && i + 1 < argc) {
            import_dir = argv[++i];
        } else if (!strcmp(argv[i], "--import-mii") && i + 2 < argc) {
            import_mii = argv[++i];
            import_slot = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--auto-install") && i + 1 < argc) {
            auto_dump = argv[++i];
        } else if (!strcmp(argv[i], "--play")) {
            play_now = true;
        }
    }
    if (import_mii) import_dir = "";
    if (import_dir) shot = nullptr;

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return 1;
    int ww = 1600, wh = 900;
    SDL_Rect usable;
    if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable) && usable.w > 0 && usable.h > 0) {
        ww = usable.w * 7 / 10; wh = ww * 9 / 16;
        if (wh > usable.h * 8 / 10) { wh = usable.h * 8 / 10; ww = wh * 16 / 9; }
    }
    SDL_Window* window = SDL_CreateWindow("Tomodachi Life PC Plus", ww, wh,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (shot || import_dir || auto_dump || play_now ? SDL_WINDOW_HIDDEN : 0));
    SDL_Renderer* renderer = window ? SDL_CreateRenderer(window, nullptr) : nullptr;
    if (!renderer) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tomodachi Life", SDL_GetError(), nullptr); return 1; }
    SDL_SetRenderVSync(renderer, 1);
    SDL_SetWindowMinimumSize(window, 960, 540);
    set_icon(window);

    int rc = 0;
    {
        Launcher launcher(window, renderer, theme_override);
        if (const char* te = getenv("LAUNCHER_TEST_EXIT")) launcher.test_exit(te);
        if (auto_dump) launcher.auto_install(auto_dump);
        else if (play_now && !shot && !import_dir) launcher.play_direct();
        if (import_mii) {
            const std::string res = launcher.import_mii_now(import_mii, import_slot);
            printf("%s\n", res.c_str()); fflush(stdout);
            if (res.rfind("OK:", 0) != 0) rc = 1;
        } else if (import_dir) {
            printf("%s\n", launcher.import_now(import_dir).c_str()); fflush(stdout);
        }

        SDL_Texture* target = shot ? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, 1600, 900) : nullptr;
        if (shot) launcher.open_screen(shot_screen);
        Uint64 last = SDL_GetTicksNS(), started = last;
        while (!import_dir && launcher.running()) {
            SDL_Event e;
            if (launcher.game_running() ? SDL_WaitEventTimeout(&e, 250) : SDL_PollEvent(&e)) {
                do launcher.event(e);
                while (SDL_PollEvent(&e));
            }
            const Uint64 now = SDL_GetTicksNS();
            launcher.update(std::min(0.1f, (now - last) / 1e9f));
            last = now;
            if (launcher.game_running()) continue;
            if (target) SDL_SetRenderTarget(renderer, target);
            launcher.draw(target);
            if (target && now - started > 500000000ull) {
                SDL_Surface* px = SDL_RenderReadPixels(renderer, nullptr);
                const bool ok = px && SDL_SaveBMP(px, shot);
                if (px) SDL_DestroySurface(px);
                printf("%s %s\n", ok ? "saved" : "could not save", shot);
                break;
            }
            SDL_RenderPresent(renderer);
        }
        if (auto_dump) rc = launcher.auto_result();
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return rc;
}
