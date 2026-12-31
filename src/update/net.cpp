#include "update/net.h"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <format>
#include <fstream>
#include <functional>
#include <vector>

#include "version.h"

namespace e33::update::net {

namespace {

std::wstring widen(std::string_view s) {
    if (s.empty()) return {};
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), static_cast<int>(w.size()));
    return w;
}

struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    explicit operator bool() const { return h != nullptr; }
};

Result fail(std::string_view what) { return {false, 0, std::format("{} (error {})", what, GetLastError())}; }

// Runs the request and hands each chunk of the body to `sink`.
Result fetch(std::string_view url, int timeout_ms, const std::function<bool(const char*, size_t)>& sink) {
    const std::wstring wurl = widen(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof parts;
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    wchar_t extra[2048] = {};
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = static_cast<DWORD>(std::size(extra));
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &parts)) return fail("bad address");
    const bool https = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!https && _wcsicmp(host, L"localhost") != 0 && wcscmp(host, L"127.0.0.1") != 0) {
        return {false, 0, "only https is allowed"};
    }

    const std::wstring agent = widen(std::format("PaintedAccess/{}", kVersion));
    Handle session(WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session) return fail("WinHTTP unavailable");
    WinHttpSetTimeouts(session.h, timeout_ms, timeout_ms, timeout_ms, timeout_ms);
    Handle connection(WinHttpConnect(session.h, host, parts.nPort, 0));
    if (!connection) return fail("could not connect");
    const std::wstring object = std::wstring(path) + extra;
    Handle request(WinHttpOpenRequest(connection.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0));
    if (!request) return fail("could not make the request");
    const wchar_t* headers = L"Accept: application/vnd.github+json, application/octet-stream;q=0.9, */*;q=0.8\r\n";
    if (!WinHttpSendRequest(request.h, headers, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        return fail("no answer from the server");
    }
    DWORD status = 0;
    DWORD size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                        &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) return {false, static_cast<int>(status), std::format("the server answered {}", status)};

    std::vector<char> buf(64 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(request.h, buf.data(), static_cast<DWORD>(buf.size()), &got)) {
            Result r = fail("the download broke off");
            r.status = static_cast<int>(status);
            return r;
        }
        if (got == 0) break;
        if (!sink(buf.data(), got)) return {false, static_cast<int>(status), "could not save the file"};
    }
    return {true, static_cast<int>(status), {}};
}

// SHA-256 through Windows' CNG.
class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
            BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0);
        }
    }
    ~Sha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    bool ok() const { return hash_ != nullptr; }
    void add(const char* p, size_t n) {
        BCryptHashData(hash_, reinterpret_cast<PUCHAR>(const_cast<char*>(p)), static_cast<ULONG>(n), 0);
    }
    std::string hex() {
        unsigned char d[32] = {};
        BCryptFinishHash(hash_, d, sizeof d, 0);
        std::string s;
        for (unsigned char c : d) s += std::format("{:02x}", c);
        return s;
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

}  // namespace

Result get(std::string_view url, std::string& body, int timeout_ms) {
    body.clear();
    return fetch(url, timeout_ms, [&](const char* p, size_t n) {
        body.append(p, n);
        return body.size() < 16 * 1024 * 1024;  // a releases list is a few KB; anything huge is wrong
    });
}

Result download(std::string_view url, const std::filesystem::path& path, std::string& sha256, int timeout_ms,
                const std::function<void(size_t)>& came) {
    Sha256 h;
    if (!h.ok()) return {false, 0, "SHA-256 unavailable"};
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return {false, 0, "could not create the file"};
    Result r = fetch(url, timeout_ms, [&](const char* p, size_t n) {
        h.add(p, n);
        out.write(p, static_cast<std::streamsize>(n));
        if (came) came(n);
        return static_cast<bool>(out);
    });
    out.close();
    if (r.ok) sha256 = h.hex();
    return r;
}

std::string sha256_of(const std::filesystem::path& path) {
    Sha256 h;
    std::ifstream in(path, std::ios::binary);
    if (!h.ok() || !in) return {};
    std::vector<char> buf(1024 * 1024);
    while (in.read(buf.data(), static_cast<std::streamsize>(buf.size())) || in.gcount()) h.add(buf.data(), static_cast<size_t>(in.gcount()));
    return h.hex();
}

}  // namespace e33::update::net
