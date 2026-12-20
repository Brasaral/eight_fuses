#include "app/updater.hpp"

#include <SDL3/SDL.h>

#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>

#include "net/version.hpp"
#include "update/update.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace fs = std::filesystem;

namespace md {

namespace {

constexpr const char* kUserAgent = "eightfuses-updater";

std::string utf8(const fs::path& p) {
    const std::u8string s = p.u8string();
    return {s.begin(), s.end()};
}

#ifdef _WIN32

std::wstring wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// GET over HTTPS with WinHTTP (follows GitHub's redirects to its file
// servers); the body goes to `body` or to `file`.
bool http_get(const std::string& url, std::string* body, const fs::path* file, std::string& err) {
    const std::wstring wurl = wide(url);
    URL_COMPONENTS u{};
    u.dwStructSize = sizeof u;
    wchar_t host[256], path[2048];
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &u) || u.nScheme != INTERNET_SCHEME_HTTPS) {
        err = "BAD ADDRESS";
        return false;
    }
    HINTERNET session = WinHttpOpen(wide(kUserAgent).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)  // before Windows 8.1
        session = WinHttpOpen(wide(kUserAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET conn = session ? WinHttpConnect(session, host, u.nPort, 0) : nullptr;
    HINTERNET req = conn ? WinHttpOpenRequest(conn, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                         : nullptr;
    bool ok = false;
    if (req) {
        DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof redirect);
        WinHttpSetTimeouts(req, 15000, 15000, 30000, 60000);
        const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream\r\n";
        if (WinHttpSendRequest(req, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, size = sizeof status;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &size, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                std::ofstream out;
                if (file) out.open(*file, std::ios::binary | std::ios::trunc);
                ok = !file || static_cast<bool>(out);
                char buf[65536];
                DWORD got = 0;
                while (ok && WinHttpReadData(req, buf, sizeof buf, &got) && got > 0) {
                    if (file) {
                        out.write(buf, got);
                        ok = static_cast<bool>(out);
                    } else {
                        body->append(buf, got);
                    }
                }
                if (!ok) err = "CANNOT WRITE THE GAME FOLDER";
            } else {
                err = "SERVER SAID " + std::to_string(status);
            }
        } else {
            err = "NO CONNECTION";
        }
    } else {
        err = "NO CONNECTION";
    }
    if (req) WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

#else

// GET over HTTPS with the system's curl (on every desktop Linux and SteamOS).
bool http_get(const std::string& url, std::string* body, const fs::path* file, std::string& err) {
    std::vector<std::string> a{"curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https",
                               "--connect-timeout", "15", "--max-time", "600", "-A", kUserAgent,
                               "-H", "Accept: application/vnd.github+json, application/octet-stream"};
    if (file) {
        a.push_back("-o");
        a.push_back(utf8(*file));
    }
    a.push_back(url);
    std::vector<const char*> argv;
    for (const auto& s : a) argv.push_back(s.c_str());
    argv.push_back(nullptr);
    SDL_Process* p = SDL_CreateProcess(argv.data(), body != nullptr);
    if (!p) {
        err = "CURL IS MISSING";
        return false;
    }
    int code = -1;
    if (body) {
        std::size_t n = 0;
        void* data = SDL_ReadProcess(p, &n, &code);
        if (data) body->assign(static_cast<const char*>(data), n);
        SDL_free(data);
    } else {
        SDL_WaitProcess(p, true, &code);
    }
    SDL_DestroyProcess(p);
    if (code != 0) err = code == 6 || code == 7 || code == 28 ? "NO CONNECTION" : "DOWNLOAD FAILED";
    return code == 0;
}

#endif

// Runs `exe --expect-version v`: a good download starts and agrees.
bool reports_version(const fs::path& exe, const std::string& version) {
    const std::string e = utf8(exe);
    const char* argv[] = {e.c_str(), "--expect-version", version.c_str(), nullptr};
    SDL_Process* p = SDL_CreateProcess(argv, false);
    if (!p) return false;
    int code = -1;
    bool done = false;
    for (int i = 0; i < 300 && !(done = SDL_WaitProcess(p, false, &code)); ++i) SDL_Delay(100);
    if (!done) {
        SDL_KillProcess(p, true);
        SDL_WaitProcess(p, true, &code);
        code = -1;
    }
    SDL_DestroyProcess(p);
    return done && code == 0;
}

fs::path new_path(const fs::path& exe) {
    fs::path p = exe;
#ifdef _WIN32
    p.replace_extension(".new.exe");
#else
    p += ".new";
#endif
    return p;
}

fs::path old_path(const fs::path& exe) {
    fs::path p = exe;
    p += ".old";
    return p;
}

}  // namespace

fs::path self_path() {
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    buf.resize(n);
    return fs::path(buf);
#else
    std::error_code ec;
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? fs::path{} : p;
#endif
}

struct Updater::Shared {
    mutable std::mutex m;
    State state = State::Idle;
    std::string message;
    std::optional<update::Release> release;
    bool busy = false;

    void set(State st, std::string msg = {}) {
        std::lock_guard lock(m);
        state = st;
        message = std::move(msg);
        busy = false;
    }
};

std::unique_ptr<Updater> Updater::start(std::vector<std::string> args) {
#ifdef EIGHTFUSES_UPDATE_REPO
    const std::string asset = update::platform_asset();
    if (asset.empty() || self_path().empty()) return nullptr;
    std::unique_ptr<Updater> u(new Updater(std::move(args)));
    std::thread([s = u->s_, asset] {
        std::string body, err;
        const std::string url = "https://api.github.com/repos/" EIGHTFUSES_UPDATE_REPO "/releases/latest";
        if (!http_get(url, &body, nullptr, err)) {
            std::fprintf(stderr, "eightfuses: update check: %s\n", err.c_str());
            return;
        }
        auto r = update::parse_release(body, asset);
        if (!r || !update::is_newer(r->version, game_version())) return;
        std::lock_guard lock(s->m);
        s->release = std::move(r);
        s->state = State::Available;
    }).detach();
    return u;
#else
    (void)args;
    return nullptr;
#endif
}

Updater::Updater(std::vector<std::string> args) : s_(std::make_shared<Shared>()), args_(std::move(args)) {}
Updater::~Updater() = default;

Updater::State Updater::state() const {
    std::lock_guard lock(s_->m);
    return s_->state;
}

std::string Updater::version() const {
    std::lock_guard lock(s_->m);
    return s_->release ? s_->release->version : "";
}

std::string Updater::message() const {
    std::lock_guard lock(s_->m);
    return s_->message;
}

void Updater::install() {
    update::Release r;
    {
        std::lock_guard lock(s_->m);
        if (!s_->release || s_->busy || s_->state == State::Ready) return;
        s_->busy = true;
        s_->state = State::Working;
        s_->message.clear();
        r = *s_->release;
    }
    std::thread([s = s_, r] {
        const std::string asset = update::platform_asset();
        const fs::path exe = self_path(), fresh = new_path(exe);
        std::string sums, err;
        if (!http_get(r.sums_url, &sums, nullptr, err)) return s->set(State::Failed, err);
        const auto want = update::find_sum(sums, asset);
        if (!want) return s->set(State::Failed, "NO CHECKSUM IN THE RELEASE");
        std::error_code ec;
        fs::remove(fresh, ec);
        if (!http_get(r.exe_url, nullptr, &fresh, err)) {
            fs::remove(fresh, ec);
            return s->set(State::Failed, err);
        }
        if (update::sha256_file(fresh) != *want) {
            fs::remove(fresh, ec);
            return s->set(State::Failed, "THE DOWNLOAD IS DAMAGED");
        }
#ifndef _WIN32
        fs::permissions(fresh, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                   fs::perms::others_read | fs::perms::others_exec, ec);
#endif
        if (!reports_version(fresh, r.version)) {
            fs::remove(fresh, ec);
            return s->set(State::Failed, "THE NEW VERSION DOES NOT START");
        }
#ifdef _WIN32
        // A running executable cannot be replaced, but it can be renamed.
        const fs::path old = old_path(exe);
        fs::remove(old, ec);
        fs::rename(exe, old, ec);
        if (ec) {
            fs::remove(fresh, ec);
            return s->set(State::Failed, "CANNOT REPLACE THE GAME");
        }
        fs::rename(fresh, exe, ec);
        if (ec) {
            fs::rename(old, exe, ec);
            return s->set(State::Failed, "CANNOT REPLACE THE GAME");
        }
#else
        fs::rename(fresh, exe, ec);
        if (ec) {
            fs::remove(fresh, ec);
            return s->set(State::Failed, "CANNOT REPLACE THE GAME");
        }
#endif
        std::fprintf(stderr, "eightfuses: updated to %s\n", r.version.c_str());
        s->set(State::Ready);
    }).detach();
}

bool Updater::restart() {
    const std::string exe = utf8(self_path());  // the new file, under the old name
    std::vector<const char*> argv{exe.c_str()};
    for (std::size_t i = 1; i < args_.size(); ++i) argv.push_back(args_[i].c_str());
    argv.push_back(nullptr);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    SDL_Process* p = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!p) return false;
    SDL_DestroyProcess(p);
    return true;
}

void Updater::clean_up() {
    const fs::path exe = self_path();
    if (exe.empty()) return;
    std::error_code ec;
    fs::remove(new_path(exe), ec);
    // the old process may still be exiting; try for a moment
    for (int i = 0; i < 10 && fs::exists(old_path(exe), ec); ++i) {
        if (fs::remove(old_path(exe), ec)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

}  // namespace md
