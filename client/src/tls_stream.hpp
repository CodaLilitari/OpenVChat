// OpenVChat SDL3 Client — TLS over a non-blocking socket, for one thread.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#ifndef __EMSCRIPTEN__

#include "net_util.hpp"

#include <functional>
#include <memory>
#include <string>

namespace openvchat {

class TlsStream {
public:
    TlsStream();
    ~TlsStream();

    static bool available();

    // Shakes hands and makes sure that this is the server we asked for: its certificate must be vouched
    // for by an authority this computer trusts and carry the server's name, or be exactly the one whose
    // SHA-256 is `pin`. Otherwise nothing is sent, `why` says what is wrong, and `fingerprint` is the
    // certificate's SHA-256.
    bool start(net::Socket sock, const std::string& host, const std::string& pin,
               const std::function<bool()>& give_up, std::string& why, std::string& fingerprint);

    // As net::send_some and net::receive_some.
    int write(const void* data, size_t len);
    int read(void* data, size_t len);
    // Does writing wait for something to be read first?
    bool write_waits_for_read() const;

    void finish();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openvchat

#endif // !__EMSCRIPTEN__
