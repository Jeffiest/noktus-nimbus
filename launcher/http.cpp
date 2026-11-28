#include "http.hpp"

#include <algorithm>
#include <chrono>
#include <cwchar>
#include <format>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

namespace noktus::launcher::http {

namespace {

// An update's description is a few kilobytes: a minute is far more than it needs. A download has no limit on the whole, which a slow line
// needs, only on how long nothing arrives.
constexpr long kConnectSeconds = 15;
constexpr long kSmallSeconds = 60;
constexpr long kStallSeconds = 30;
constexpr long kRedirects = 10; // GitHub's asset links redirect once, to the file's own host

std::string Named(const std::filesystem::path &path) {
    const std::u8string text = path.u8string();
    return std::string(reinterpret_cast<const char *>(text.data()), text.size());
}

// Hands each piece of the final answer's body to `take`, with that answer's status. A request ends when `take` or `progress` says so (false),
// which is then not an answer: the caller says why.
using Take = std::function<bool(long status, const char *data, std::size_t size)>;

bool Fetch(const Request &request, bool brief, const Take &take, const Progress &progress, long &status, std::string &error);

} // namespace

bool Get(const Request &request, std::size_t most, long &status, std::string &body, std::string &error, const Progress &progress) {
    body.clear();
    bool too_large = false;
    const Take take = [&](long, const char *data, std::size_t size) {
        if (body.size() + size > most) {
            too_large = true;
            return false;
        }
        body.append(data, size);
        return true;
    };
    if (!Fetch(request, true, take, progress, status, error)) {
        if (too_large) {
            error = std::format("the answer was larger than the {} bytes expected", most);
        }
        return false;
    }
    return true;
}

bool Download(const Request &request, const std::filesystem::path &into, const Progress &progress, std::string &error) {
    std::ofstream stream(into, std::ios::binary | std::ios::trunc);
    if (!stream) {
        error = "can't write " + Named(into);
        return false;
    }
    // Only the file itself is kept: an error's page isn't.
    bool       unwritten = false;
    const Take take = [&](long status, const char *data, std::size_t size) {
        if (status != 200) {
            return true;
        }
        stream.write(data, static_cast<std::streamsize>(size));
        unwritten = !stream;
        return !unwritten;
    };
    long status = 0;
    if (!Fetch(request, false, take, progress, status, error)) {
        if (unwritten) {
            error = "can't write " + Named(into) + ": the disk may be full";
        }
        return false;
    }
    stream.close();
    if (!stream) {
        error = "can't write " + Named(into) + ": the disk may be full";
        return false;
    }
    if (status != 200) {
        error = std::format("the server answered {}", status);
        return false;
    }
    return true;
}

namespace {

bool AllowedUrl(const Request &request, std::string &error) {
    if (request.url.starts_with("https://") || (request.allow_http && request.url.starts_with("http://"))) {
        return true;
    }
    error = "not an https address: " + request.url;
    return false;
}

#ifdef _WIN32

std::wstring Wide(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    const int    size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

// WinHTTP's errors are worded by winhttp.dll, not the system.
std::string Worded(DWORD code) {
    wchar_t    *words = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_HMODULE | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                        GetModuleHandleW(L"winhttp.dll"), code, 0, reinterpret_cast<wchar_t *>(&words), 0, nullptr);
    std::string text;
    if (length > 0 && words != nullptr) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, words, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
        text.resize(static_cast<std::size_t>(size));
        WideCharToMultiByte(CP_UTF8, 0, words, static_cast<int>(length), text.data(), size, nullptr, nullptr);
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' || text.back() == '.')) {
            text.pop_back();
        }
    }
    LocalFree(words);
    return text.empty() ? std::format("error {}", code) : std::format("{} (error {})", text, code);
}

struct Closed {
    HINTERNET handle = nullptr;
    ~Closed() {
        if (handle != nullptr) {
            WinHttpCloseHandle(handle);
        }
    }
};

} // namespace

bool Available(std::string &) {
    return true; // WinHTTP is part of every Windows
}

namespace {

bool Fetch(const Request &request, bool brief, const Take &take, const Progress &progress, long &status, std::string &error) {
    status = 0;
    if (!AllowedUrl(request, error)) {
        return false;
    }
    const auto failed = [&](const char *doing) {
        error = std::format("{}: {}", doing, Worded(GetLastError()));
        return false;
    };
    // The system's proxy settings, as a browser would use them; the automatic kind is Windows 8.1's, and older ones take the default.
#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
    const std::wstring agent = Wide(request.user_agent);
    Closed             session{WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (session.handle == nullptr) {
        session.handle = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (session.handle == nullptr) {
        return failed("can't start WinHTTP");
    }
    // The receive timeout is for each read, so it's also how long a download may stall.
    const int connect = static_cast<int>(kConnectSeconds * 1000);
    const int receive = static_cast<int>((brief ? kSmallSeconds : kStallSeconds) * 1000);
    WinHttpSetTimeouts(session.handle, connect, connect, receive, receive);

    const std::wstring url = Wide(request.url);
    URL_COMPONENTS     parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &parts)) {
        return failed("can't read the address");
    }
    const bool         secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring       path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    if (path.empty()) {
        path = L"/";
    }

    Closed connection{WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0)};
    if (connection.handle == nullptr) {
        return failed("can't connect");
    }
    Closed exchange{WinHttpOpenRequest(connection.handle, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       secure ? WINHTTP_FLAG_SECURE : 0)};
    if (exchange.handle == nullptr) {
        return failed("can't make the request");
    }
    // Redirects are followed by WinHTTP itself, to any https host but never from https down to http.
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    WinHttpSetOption(exchange.handle, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    DWORD redirects = kRedirects;
    WinHttpSetOption(exchange.handle, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &redirects, sizeof(redirects));
    std::wstring headers;
    for (const std::string &line : request.headers) {
        headers += Wide(line) + L"\r\n";
    }
    if (!headers.empty() && !WinHttpAddRequestHeaders(exchange.handle, headers.c_str(), static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD)) {
        return failed("can't make the request");
    }
    if (!WinHttpSendRequest(exchange.handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        return failed("can't send the request");
    }
    if (!WinHttpReceiveResponse(exchange.handle, nullptr)) {
        return failed("no answer");
    }
    DWORD code = 0;
    DWORD size = sizeof(code);
    if (!WinHttpQueryHeaders(exchange.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size,
                             WINHTTP_NO_HEADER_INDEX)) {
        return failed("no answer");
    }
    status = static_cast<long>(code);
    // Its length as text, which isn't limited to 32 bits as the number form is.
    std::uint64_t total = 0;
    wchar_t       length[32] = {};
    DWORD         length_size = sizeof(length);
    if (WinHttpQueryHeaders(exchange.handle, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, length, &length_size, WINHTTP_NO_HEADER_INDEX)) {
        total = std::wcstoull(length, nullptr, 10);
    }

    const auto        began = std::chrono::steady_clock::now();
    std::vector<char> buffer;
    std::uint64_t     done = 0;
    for (;;) {
        if (progress && !progress(done, total)) {
            error = "stopped";
            return false;
        }
        if (brief && std::chrono::steady_clock::now() - began > std::chrono::seconds(kSmallSeconds)) {
            error = "the answer took too long";
            return false;
        }
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(exchange.handle, &available)) {
            return failed("the answer stopped");
        }
        if (available == 0) {
            break;
        }
        buffer.resize(std::min<DWORD>(available, 1u << 20));
        DWORD read = 0;
        if (!WinHttpReadData(exchange.handle, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
            return failed("the answer stopped");
        }
        if (read == 0) {
            break;
        }
        done += read;
        if (!take(status, buffer.data(), read)) {
            return false;
        }
    }
    if (total > 0 && done != total) {
        error = std::format("the answer ended after {} of its {} bytes", done, total);
        return false;
    }
    return true;
}

#else

// libcurl, opened when it's first wanted. Only its stable C interface is used, by number, so its headers aren't needed to build: these are
// curl.h's values, which libcurl keeps for good.
constexpr int kOptWriteData = 10001;
constexpr int kOptUrl = 10002;
constexpr int kOptErrorBuffer = 10010;
constexpr int kOptWriteFunction = 20011;
constexpr int kOptTimeout = 13;
constexpr int kOptUserAgent = 10018;
constexpr int kOptLowSpeedLimit = 19;
constexpr int kOptLowSpeedTime = 20;
constexpr int kOptHttpHeader = 10023;
constexpr int kOptNoProgress = 43;
constexpr int kOptFollowLocation = 52;
constexpr int kOptXferInfoData = 10057;
constexpr int kOptMaxRedirs = 68;
constexpr int kOptConnectTimeout = 78;
constexpr int kOptNoSignal = 99;
constexpr int kOptProtocols = 181;      // the older form of the two below, for a libcurl before 7.85
constexpr int kOptRedirProtocols = 182;
constexpr int kOptXferInfoFunction = 20219;
constexpr int kOptProtocolsStr = 10318;
constexpr int kOptRedirProtocolsStr = 10319;
constexpr int kInfoResponseCode = 0x200002;
constexpr long kProtoHttp = 1;
constexpr long kProtoHttps = 2;
constexpr int  kOk = 0;
constexpr int  kAborted = 42;
constexpr long kGlobalDefault = 3;
constexpr std::size_t kErrorSize = 256;

struct List;

struct Curl {
    void *library = nullptr;
    std::string why; // if it couldn't be opened
    int (*global_init)(long) = nullptr;
    void *(*easy_init)() = nullptr;
    int (*easy_setopt)(void *, int, ...) = nullptr;
    int (*easy_perform)(void *) = nullptr;
    int (*easy_getinfo)(void *, int, ...) = nullptr;
    void (*easy_cleanup)(void *) = nullptr;
    const char *(*easy_strerror)(int) = nullptr;
    List *(*slist_append)(List *, const char *) = nullptr;
    void (*slist_free_all)(List *) = nullptr;
};

template <class Function>
bool Find(void *library, const char *name, Function &function) {
    function = reinterpret_cast<Function>(dlsym(library, name));
    return function != nullptr;
}

const Curl &Library() {
    static const Curl curl = [] {
        Curl found;
        // libcurl4's name, then the GnuTLS build's, which some systems (Ubuntu's) install where they don't the other; the same interface.
        for (const char *name : {"libcurl.so.4", "libcurl-gnutls.so.4"}) {
            found.library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (found.library != nullptr) {
                break;
            }
        }
        if (found.library == nullptr) {
            found.why = "libcurl isn't installed (libcurl.so.4), which the launcher needs to look for updates";
            return found;
        }
        void *library = found.library;
        if (!Find(library, "curl_global_init", found.global_init) || !Find(library, "curl_easy_init", found.easy_init) ||
            !Find(library, "curl_easy_setopt", found.easy_setopt) || !Find(library, "curl_easy_perform", found.easy_perform) ||
            !Find(library, "curl_easy_getinfo", found.easy_getinfo) || !Find(library, "curl_easy_cleanup", found.easy_cleanup) ||
            !Find(library, "curl_easy_strerror", found.easy_strerror) || !Find(library, "curl_slist_append", found.slist_append) ||
            !Find(library, "curl_slist_free_all", found.slist_free_all)) {
            found.why = "the installed libcurl is missing what the launcher needs";
            return found;
        }
        // Once, before any request: before 7.84 it isn't safe to call while another thread uses libcurl.
        if (found.global_init(kGlobalDefault) != kOk) {
            found.why = "libcurl couldn't start";
        }
        return found;
    }();
    return curl;
}

struct Transfer {
    const Curl     *curl = nullptr;
    void           *handle = nullptr;
    const Take     *take = nullptr;
    const Progress *progress = nullptr;
    bool            stopped = false;
};

std::size_t Written(char *data, std::size_t size, std::size_t count, void *user) {
    auto *transfer = static_cast<Transfer *>(user);
    long  status = 0;
    transfer->curl->easy_getinfo(transfer->handle, kInfoResponseCode, &status);
    return (*transfer->take)(status, data, size * count) ? size * count : 0;
}

int Moved(void *user, std::int64_t total, std::int64_t done, std::int64_t, std::int64_t) {
    auto *transfer = static_cast<Transfer *>(user);
    if (*transfer->progress && !(*transfer->progress)(static_cast<std::uint64_t>(done), static_cast<std::uint64_t>(total))) {
        transfer->stopped = true;
        return 1;
    }
    return 0;
}

} // namespace

bool Available(std::string &why) {
    why = Library().why;
    return why.empty();
}

namespace {

bool Fetch(const Request &request, bool brief, const Take &take, const Progress &progress, long &status, std::string &error) {
    status = 0;
    const Curl &curl = Library();
    if (!curl.why.empty()) {
        error = curl.why;
        return false;
    }
    if (!AllowedUrl(request, error)) {
        return false;
    }
    void *handle = curl.easy_init();
    if (handle == nullptr) {
        error = "libcurl couldn't start a request";
        return false;
    }
    List *headers = nullptr;
    for (const std::string &line : request.headers) {
        headers = curl.slist_append(headers, line.c_str());
    }
    Transfer transfer{&curl, handle, &take, &progress};
    char     words[kErrorSize] = {};
    curl.easy_setopt(handle, kOptUrl, request.url.c_str());
    curl.easy_setopt(handle, kOptUserAgent, request.user_agent.c_str());
    curl.easy_setopt(handle, kOptHttpHeader, headers);
    curl.easy_setopt(handle, kOptErrorBuffer, words);
    curl.easy_setopt(handle, kOptNoSignal, 1L); // its own thread: no signals for timeouts
    curl.easy_setopt(handle, kOptFollowLocation, 1L);
    curl.easy_setopt(handle, kOptMaxRedirs, kRedirects);
    // Only https, there and through every redirect, unless a test asked for plain http.
    if (curl.easy_setopt(handle, kOptProtocolsStr, request.allow_http ? "http,https" : "https") != kOk ||
        curl.easy_setopt(handle, kOptRedirProtocolsStr, request.allow_http ? "http,https" : "https") != kOk) {
        curl.easy_setopt(handle, kOptProtocols, request.allow_http ? kProtoHttp | kProtoHttps : kProtoHttps);
        curl.easy_setopt(handle, kOptRedirProtocols, request.allow_http ? kProtoHttp | kProtoHttps : kProtoHttps);
    }
    curl.easy_setopt(handle, kOptConnectTimeout, kConnectSeconds);
    if (brief) {
        curl.easy_setopt(handle, kOptTimeout, kSmallSeconds);
    }
    curl.easy_setopt(handle, kOptLowSpeedLimit, 1L);
    curl.easy_setopt(handle, kOptLowSpeedTime, kStallSeconds);
    curl.easy_setopt(handle, kOptWriteFunction, &Written);
    curl.easy_setopt(handle, kOptWriteData, &transfer);
    curl.easy_setopt(handle, kOptXferInfoFunction, &Moved);
    curl.easy_setopt(handle, kOptXferInfoData, &transfer);
    curl.easy_setopt(handle, kOptNoProgress, progress ? 0L : 1L);

    const int result = curl.easy_perform(handle);
    curl.easy_getinfo(handle, kInfoResponseCode, &status);
    if (result != kOk) {
        error = transfer.stopped || result == kAborted ? std::string("stopped") : words[0] != '\0' ? std::string(words) : curl.easy_strerror(result);
    }
    curl.easy_cleanup(handle);
    curl.slist_free_all(headers);
    return result == kOk;
}

#endif

} // namespace

} // namespace noktus::launcher::http
