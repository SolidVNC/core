// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Web requests with the libcurl of the system. The program loads it at the
// first use. The numbers are those of its public interface, which are fixed.
#include <dlfcn.h>

#include <string>

#include "http_limits.h"
#include "solidvnc/base/error.h"
#include "solidvnc/sso/http.h"

namespace solidvnc::sso {
namespace {

constexpr long kAllFunctions = 3;  ///< CURL_GLOBAL_ALL
constexpr int kStatus = 0x200002;  ///< CURLINFO_RESPONSE_CODE

/** The options that we use, from CURLoption. */
enum Option : int {
    kWriteData = 10001,
    kUrl = 10002,
    kWriteFunction = 20011,
    kFormSize = 60,
    kNoSignal = 99,
    kTimeoutMs = 155,
    kForm = 10015,
    kUserAgent = 10018,
    kProtocols = 181,
};
constexpr long kHttps = 2;  ///< CURLPROTO_HTTPS

using Handle = void*;

/** The functions of libcurl. */
struct Library {
    /** Get the library. Its functions are null if the computer has none. */
    static const Library& get() {
        static const Library library;
        return library;
    }

    int (*prepare)(long) = nullptr;
    Handle (*open)() = nullptr;
    int (*setOption)(Handle, int, ...) = nullptr;
    int (*perform)(Handle) = nullptr;
    int (*getInfo)(Handle, int, ...) = nullptr;
    const char* (*errorText)(int) = nullptr;
    void (*close)(Handle) = nullptr;
    bool complete = false;

private:
    Library() {
        for (const char* file : {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.4.dylib", "/usr/lib/libcurl.4.dylib"}) {
            handle_ = dlopen(file, RTLD_NOW | RTLD_LOCAL);
            if (handle_ != nullptr) break;
        }
        complete = handle_ != nullptr && load(prepare, "curl_global_init") && load(open, "curl_easy_init") &&
                   load(setOption, "curl_easy_setopt") && load(perform, "curl_easy_perform") &&
                   load(getInfo, "curl_easy_getinfo") && load(errorText, "curl_easy_strerror") &&
                   load(close, "curl_easy_cleanup") && prepare(kAllFunctions) == 0;
    }

    /**
     * Find a function.
     * @param function  Receives the address.
     * @param name      The name.
     * @return False if the library does not have it.
     */
    template <class Function>
    bool load(Function& function, const char* name) {
        function = reinterpret_cast<Function>(dlsym(handle_, name));
        return function != nullptr;
    }

    void* handle_ = nullptr;
};

/**
 * Receive a part of an answer. libcurl calls this function.
 * @param data    The data.
 * @param size    Always 1.
 * @param count   The number of bytes.
 * @param target  The text that receives the data.
 * @return The number of bytes, or 0 to stop.
 */
std::size_t receive(const char* data, std::size_t size, std::size_t count, void* target) {
    auto& body = *static_cast<std::string*>(target);
    if (body.size() + size * count > kMaxHttpBody) return 0;
    body.append(data, size * count);
    return size * count;
}

/** Sends each request on a new connection. */
class CurlClient final : public HttpClient {
public:
    HttpResponse send(const std::string& url, const std::string& form) override {
        const Library& curl = Library::get();
        const std::unique_ptr<void, void (*)(Handle)> handle(curl.open(), curl.close);
        if (!handle) throw NetworkError("The web request could not start.");
        HttpResponse response;
        curl.setOption(handle.get(), kUrl, url.c_str());
        curl.setOption(handle.get(), kProtocols, kHttps);
        curl.setOption(handle.get(), kNoSignal, 1L);
        curl.setOption(handle.get(), kTimeoutMs, static_cast<long>(kHttpTimeout.count()));
        curl.setOption(handle.get(), kUserAgent, kHttpUserAgent);
        curl.setOption(handle.get(), kWriteFunction, &receive);
        curl.setOption(handle.get(), kWriteData, &response.body);
        if (!form.empty()) {
            curl.setOption(handle.get(), kFormSize, static_cast<long>(form.size()));
            curl.setOption(handle.get(), kForm, form.c_str());
        }
        const int error = curl.perform(handle.get());
        if (error != 0) throw NetworkError(std::string("The account service: ") + curl.errorText(error));
        long status = 0;
        curl.getInfo(handle.get(), kStatus, &status);
        response.status = static_cast<int>(status);
        return response;
    }
};

}  // namespace

std::unique_ptr<HttpClient> makeHttpClient() {
    if (!Library::get().complete) return nullptr;
    return std::make_unique<CurlClient>();
}

}  // namespace solidvnc::sso
