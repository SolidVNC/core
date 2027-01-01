// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <memory>
#include <string>

namespace solidvnc::sso {

/** The answer of a web server. */
struct HttpResponse {
    int status = 0;    ///< For example 200.
    std::string body;  ///< Up to 1 MB.
};

/** Sends requests to web servers. All functions are safe in all threads. */
class HttpClient {
public:
    virtual ~HttpClient() = default;

    /**
     * Send one request, and wait for the answer. The client must examine the
     * certificate of the server, and it must not follow a redirection.
     * @param url   The address, which starts with "https://".
     * @param form  The data of a form for a POST request, or an empty text for a GET request.
     * @throws NetworkError  There is no answer, or the certificate is not correct.
     */
    virtual HttpResponse send(const std::string& url, const std::string& form) = 0;
};

/**
 * Make a client that uses the library of the system: WinHTTP on Windows, and
 * libcurl on other systems. It uses the certificates and the proxy of the system.
 * @return The client, or null if the system has no such library.
 */
std::unique_ptr<HttpClient> makeHttpClient();

}  // namespace solidvnc::sso
