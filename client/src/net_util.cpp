// OpenVChat SDL3 Client — the few socket calls that differ between systems.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "net_util.hpp"

#ifndef __EMSCRIPTEN__

#ifndef _WIN32
#  include <cerrno>
#  include <csignal>
#  include <fcntl.h>
#  include <poll.h>
#  include <unistd.h>
#endif

#include <algorithm>
#include <chrono>

namespace openvchat::net {

void init() {
    static const bool once = [] {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
#else
        std::signal(SIGPIPE, SIG_IGN);
#endif
        return true;
    }();
    (void)once;
}

void close(Socket s) {
    if (s == kNone) return;
#ifdef _WIN32
    ::closesocket(s);
#else
    ::close(s);
#endif
}

void finish(Socket s, int max_ms) {
    if (s == kNone) return;
#ifdef _WIN32
    ::shutdown(s, SD_SEND);
#else
    ::shutdown(s, SHUT_WR);
#endif
    // Closing with unread bytes would reset the connection and take the last answer with it. So this reads on until
    // the other side has closed too, or its time is up.
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(max_ms);
    char ignored[16 * 1024];
    while (Clock::now() < deadline) {
        const int n = receive_some(s, ignored, sizeof(ignored));
        if (n < 0) break;
        if (n == 0) wait(s, true, false, 20);
    }
    close(s);
}

bool make_nonblocking(Socket s) {
#ifdef _WIN32
    u_long on = 1;
    return ::ioctlsocket(s, FIONBIO, &on) == 0;
#else
    const int flags = ::fcntl(s, F_GETFL, 0);
    return flags >= 0 && ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

bool would_block() {
#ifdef _WIN32
    const int e = ::WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS || e == WSAEINTR;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
#endif
}

Ready wait(Socket s, bool want_read, bool want_write, int timeout_ms) {
    Ready out;
#ifdef _WIN32
    // WSAPoll did not report failed connections before Windows 10 2004; select does, as exceptions.
    fd_set r, w, e;
    FD_ZERO(&r);
    FD_ZERO(&w);
    FD_ZERO(&e);
    if (want_read) FD_SET(s, &r);
    if (want_write) FD_SET(s, &w);
    FD_SET(s, &e);
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    if (::select(0, &r, &w, &e, &tv) > 0) {
        const bool failed = FD_ISSET(s, &e) != 0;
        out.read = want_read && (failed || FD_ISSET(s, &r));
        out.write = want_write && (failed || FD_ISSET(s, &w));
    }
#else
    pollfd p{s, static_cast<short>((want_read ? POLLIN : 0) | (want_write ? POLLOUT : 0)), 0};
    if (::poll(&p, 1, timeout_ms) > 0) {
        const bool failed = (p.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
        out.read = want_read && (failed || (p.revents & POLLIN));
        out.write = want_write && (failed || (p.revents & POLLOUT));
    }
#endif
    return out;
}

int send_some(Socket s, const void* data, size_t len) {
#ifdef MSG_NOSIGNAL
    constexpr int flags = MSG_NOSIGNAL;
#else
    constexpr int flags = 0;
#endif
    const int n = static_cast<int>(::send(s, static_cast<const char*>(data),
                                          static_cast<int>(std::min<size_t>(len, 1u << 20)), flags));
    return n > 0 ? n : would_block() ? 0 : -1;
}

int receive_some(Socket s, void* data, size_t len) {
    const int n = static_cast<int>(::recv(s, static_cast<char*>(data),
                                          static_cast<int>(std::min<size_t>(len, 1u << 20)), 0));
    if (n > 0) return n;
    return n < 0 && would_block() ? 0 : -1;
}

} // namespace openvchat::net

#endif // !__EMSCRIPTEN__
