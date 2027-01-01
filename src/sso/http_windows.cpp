// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Web requests with WinHTTP, from Windows 2000 with Service Pack 3. Older
// systems do not have it, thus the program loads the functions at the first use.
#include <windows.h>

#include <winhttp.h>

#include <array>
#include <string>

#include "http_limits.h"
#include "solidvnc/base/error.h"
#include "solidvnc/base/unicode.h"
#include "solidvnc/sso/http.h"

namespace solidvnc::sso {
namespace {

/** The functions of WinHTTP. */
struct Library {
    /** Get the library. Its functions are null if this version of Windows has none. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    decltype(&WinHttpOpen) open = nullptr;
    decltype(&WinHttpCrackUrl) splitUrl = nullptr;
    decltype(&WinHttpSetTimeouts) setTimeouts = nullptr;
    decltype(&WinHttpConnect) connect = nullptr;
    decltype(&WinHttpOpenRequest) openRequest = nullptr;
    decltype(&WinHttpSetOption) setOption = nullptr;
    decltype(&WinHttpSendRequest) sendRequest = nullptr;
    decltype(&WinHttpReceiveResponse) receiveResponse = nullptr;
    decltype(&WinHttpQueryHeaders) queryHeaders = nullptr;
    decltype(&WinHttpReadData) readData = nullptr;
    decltype(&WinHttpCloseHandle) close = nullptr;
    bool complete = false;

private:
    Library() {
        library_ = LoadLibraryA("winhttp.dll");
        complete = library_ != nullptr && load(open, "WinHttpOpen") && load(splitUrl, "WinHttpCrackUrl") &&
                   load(setTimeouts, "WinHttpSetTimeouts") && load(connect, "WinHttpConnect") &&
                   load(openRequest, "WinHttpOpenRequest") && load(setOption, "WinHttpSetOption") &&
                   load(sendRequest, "WinHttpSendRequest") && load(receiveResponse, "WinHttpReceiveResponse") &&
                   load(queryHeaders, "WinHttpQueryHeaders") && load(readData, "WinHttpReadData") &&
                   load(close, "WinHttpCloseHandle");
    }

    /**
     * Find a function.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if Windows does not have it.
     */
    template <class Function>
    bool load(Function& function, const char* name) {
        function = reinterpret_cast<Function>(reinterpret_cast<void*>(GetProcAddress(library_, name)));
        return function != nullptr;
    }

    HMODULE library_ = nullptr;
};

/**
 * Stop if a function of Windows failed.
 * @param good  The result of the function.
 */
void check(bool good) {
    if (!good) throw NetworkError("The account service does not answer (error " + std::to_string(GetLastError()) + ").");
}

/** An object of WinHTTP. */
class Handle {
public:
    /**
     * Keep an object.
     * @param value  The object, or null after a failure.
     */
    explicit Handle(HINTERNET value) : value_(value) { check(value != nullptr); }
    ~Handle() { Library::get().close(value_); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    HINTERNET get() const noexcept { return value_; }

private:
    HINTERNET value_;
};

/** Sends each request on a new connection. */
class WindowsClient final : public HttpClient {
public:
    HttpResponse send(const std::string& url, const std::string& form) override {
        const Library& http = Library::get();
        const std::wstring address = utf8ToWide(url);
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof parts;
        parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
        check(http.splitUrl(address.c_str(), 0, 0, &parts) != FALSE);
        if (parts.nScheme != INTERNET_SCHEME_HTTPS) throw NetworkError("The address has no encryption.");
        const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
        const std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength + parts.dwExtraInfoLength);

        const Handle session(http.open(utf8ToWide(kHttpUserAgent).c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        const int timeout = static_cast<int>(kHttpTimeout.count());
        http.setTimeouts(session.get(), timeout, timeout, timeout, timeout);
        const Handle connection(http.connect(session.get(), host.c_str(), parts.nPort, 0));
        const Handle request(http.openRequest(connection.get(), form.empty() ? L"GET" : L"POST", path.c_str(), nullptr,
                                              WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
        check(http.setOption(request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof disabled) != FALSE);
        const wchar_t* type = form.empty() ? nullptr : L"Content-Type: application/x-www-form-urlencoded";
        const auto size = static_cast<DWORD>(form.size());
        check(http.sendRequest(request.get(), type, type == nullptr ? 0 : static_cast<DWORD>(-1),
                               const_cast<char*>(form.data()), size, size, 0) != FALSE);
        check(http.receiveResponse(request.get(), nullptr) != FALSE);

        HttpResponse response;
        DWORD status = 0;
        DWORD statusSize = sizeof status;
        check(http.queryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status,
                                &statusSize, nullptr) != FALSE);
        response.status = static_cast<int>(status);
        std::array<char, 8192> buffer;
        for (DWORD count = 1; count > 0;) {
            check(http.readData(request.get(), buffer.data(), static_cast<DWORD>(buffer.size()), &count) != FALSE);
            if (response.body.size() + count > kMaxHttpBody) throw NetworkError("The answer is too long.");
            response.body.append(buffer.data(), count);
        }
        return response;
    }
};

}  // namespace

std::unique_ptr<HttpClient> makeHttpClient() {
    if (!Library::get().complete) return nullptr;
    return std::make_unique<WindowsClient>();
}

}  // namespace solidvnc::sso
