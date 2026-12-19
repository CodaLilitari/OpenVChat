// OpenVChat SDL3 Client — V-Chat 2.0 IRC presence session implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "irc_session.hpp"

#include "vchat/binary.hpp"
#include "vchat/vwp.hpp"

#ifdef __EMSCRIPTEN__
#  include <emscripten/websocket.h>
   using SocketHandle = EMSCRIPTEN_WEBSOCKET_T;
   constexpr SocketHandle kInvalidSocket = 0;
#elif defined(_WIN32)
#  define WIN32_LEAN_AND_MEAN
#  include <winsock2.h>
#  include <ws2tcpip.h>
   using SocketHandle = SOCKET;
   constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
#else
#  include <arpa/inet.h>
#  include <cerrno>
#  include <poll.h>
#  include <fcntl.h>
#  include <netdb.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <sys/types.h>
#  include <unistd.h>
   using SocketHandle = int;
   constexpr SocketHandle kInvalidSocket = -1;
#endif

#ifdef OPENVCHAT_HAS_OPENSSL
#  include <openssl/err.h>
#  include <openssl/ssl.h>
#  include <openssl/x509v3.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace openvchat {

namespace {

#ifndef __EMSCRIPTEN__
// Leave blocking DNS to the login worker. While a connection is in progress,
// only its owner touches the socket. Cancel wakes the worker without racing a
// close against a descriptor that may have been recycled.
bool dial(SocketHandle sock, const addrinfo& address, int timeout_ms,
          const std::atomic<bool>& cancelled) {
    if (cancelled.load()) return false;
#ifdef _WIN32
    u_long mode = 1;
    if (ioctlsocket(sock, FIONBIO, &mode) != 0) return false;
#else
    const int flags = fcntl(sock, F_GETFL);
    if (flags == -1 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) != 0) return false;
#endif
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    if (::connect(sock, address.ai_addr, static_cast<int>(address.ai_addrlen)) != 0) {
#ifdef _WIN32
        if (WSAGetLastError() != WSAEWOULDBLOCK) return false;
#else
        if (errno != EINPROGRESS) return false;
#endif
        for (;;) {
            if (cancelled.load() || std::chrono::steady_clock::now() >= deadline) return false;
#ifdef _WIN32
            fd_set writable, failed;
            FD_ZERO(&writable);
            FD_ZERO(&failed);
            FD_SET(sock, &writable);
            FD_SET(sock, &failed);
            timeval wait{0, 100000};
            const int ready = select(0, nullptr, &writable, &failed, &wait);
            if (ready < 0 || (ready && FD_ISSET(sock, &failed))) return false;
            if (!ready) continue;
#else
            pollfd pfd{sock, POLLOUT, 0};
            const int ready = poll(&pfd, 1, 100);
            if (ready < 0 && errno != EINTR) return false;
            if (ready <= 0) continue;
            int error = 0;
            socklen_t size = sizeof(error);
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error) return false;
#endif
            break;
        }
    }
    if (cancelled.load()) return false;
#ifdef _WIN32
    mode = 0;
    return ioctlsocket(sock, FIONBIO, &mode) == 0;
#else
    return fcntl(sock, F_SETFL, flags) == 0;
#endif
}
#endif

std::string now_hms() {
    std::time_t t = std::time(nullptr);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char out[16];
    std::snprintf(out, sizeof(out), "%02d:%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    return std::string(out);
}

std::string clean_chat_line(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char ch : s) {
        if (ch == '\r' || ch == '\n' || ch == '\x01') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

std::string decode_incoming_text(const uint8_t* data, size_t len) {
    if (!len) return {};
    std::string raw(reinterpret_cast<const char*>(data), len);
    if (vchat::chatproto::is_valid_utf8(raw)) {
        return raw;
    }
    return vchat::chatproto::cp1252_to_utf8(raw);
}

// Strip IRC styling, including the optional colour numbers. Preserve literal
// text (including percent signs, tabs and empty lines) for the read-only view.
std::string motd_text(const std::string& raw) {
    std::string out;
    for (size_t i = 0; i < raw.size();) {
        const unsigned char ch = raw[i++];
        if (ch == 3) {
            const auto digit = [&](size_t j) { return j < raw.size() && raw[j] >= '0' && raw[j] <= '9'; };
            for (int n = 0; n < 2 && digit(i); ++n) ++i;
            if (i < raw.size() && raw[i] == ',' && digit(i + 1)) {
                ++i;
                for (int n = 0; n < 2 && digit(i); ++n) ++i;
            }
        } else if (ch == '\t' || (ch >= 32 && ch != 127)) out.push_back(static_cast<char>(ch));
    }
    return out;
}

std::string encode_outgoing_text(const std::string& utf8, bool allow_utf8) {
    if (allow_utf8) {
        // Pure ASCII is identical in UTF-8 and CP1252. For non-ASCII, if every character maps
        // cleanly to CP1252 without '?', send UTF-8 only when requested; otherwise UTF-8 as-is.
        return utf8;
    }
    return vchat::chatproto::utf8_to_cp1252(utf8);
}

void close_socket(SocketHandle s) {
    if (s == kInvalidSocket) return;
#ifdef __EMSCRIPTEN__
    emscripten_websocket_close(s, 1000, "Leaving");
    emscripten_websocket_delete(s);
#elif defined(_WIN32)
    closesocket(s);
#else
    ::close(s);
#endif
}

struct WinsockInit {
    WinsockInit() {
#ifdef _WIN32
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    }
};

#ifdef OPENVCHAT_HAS_OPENSSL
using Clock = std::chrono::steady_clock;

bool tls_nonblocking(SocketHandle s) {
#ifdef _WIN32
    u_long enable = 1;
    return ioctlsocket(s, FIONBIO, &enable) == 0;
#else
    const int flags = fcntl(s, F_GETFL);
    return flags != -1 && fcntl(s, F_SETFL, flags | O_NONBLOCK) != -1;
#endif
}

// Wait outside the OpenSSL call. A peer can send partial records or request a
// write during a read, so socket readability alone cannot justify a blocking read.
bool tls_wait(SocketHandle s, int status, Clock::time_point deadline) {
    if (status != SSL_ERROR_WANT_READ && status != SSL_ERROR_WANT_WRITE) return false;
    const short events = status == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT;
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    if (remaining <= 0) return false;
    const int timeout = static_cast<int>(std::min<int64_t>(remaining, 250));
#ifdef _WIN32
    WSAPOLLFD pfd{s, events, 0};
    return WSAPoll(&pfd, 1, timeout) >= 0;
#else
    pollfd pfd{s, events, 0};
    return poll(&pfd, 1, timeout) >= 0 || errno == EINTR;
#endif
}

bool tls_trust(SSL_CTX* ctx) {
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    if (const auto* file = std::getenv("SSL_CERT_FILE"); file && *file)
        return SSL_CTX_load_verify_locations(ctx, file, nullptr) == 1;
#if defined(_WIN32) && OPENSSL_VERSION_NUMBER >= 0x30200000L
    // Portable Windows packages do not have an OpenSSL installation tree.
    return SSL_CTX_load_verify_store(ctx, "org.openssl.winstore:") == 1;
#else
    return SSL_CTX_set_default_verify_paths(ctx) == 1;
#endif
}
#endif

} // namespace

struct IrcSession::Impl {
    SocketHandle sock = kInvalidSocket;
#ifdef OPENVCHAT_HAS_OPENSSL
    SSL_CTX* ssl_ctx = nullptr;
    SSL* ssl = nullptr;
    // A single SSL object must not be mutated concurrently. The reader waits
    // without this lock so a quiet channel can still send NICK, PONG and chat.
    std::mutex tls_mu;
#endif
    bool use_tls = false;
    bool utf8_chat = true;

    mutable std::mutex mu;
    std::condition_variable cv;
    std::mutex send_mu;

    std::string server;
    int port = 6667;
    std::string nick = "Vespera";
    std::string requested_nick;
    unsigned nick_attempt = 0;
    std::string avatar = "Default.png";
    std::string pending_password;
    std::string pending_realname;
    std::string pending_channel;
    std::vector<uint8_t> rx_buf;
    std::string worlds_root;
    std::string world_folder;
    std::string channel;
    std::string topic_world;
    MessageOfTheDay motd;
    std::string last_error;

    bool registered = false;
    bool joined = false;
    std::atomic<bool> closed{true};
    std::atomic<bool> cancelled{false};
    bool candidate = false;

    vchat::chatproto::Place me{0.0f, 0.0f, 0.0f, 64};
    std::unordered_map<std::string, RemoteMember> members;

    std::deque<ClientEvent> events;
    uint64_t next_seq = 0;

    // Adaptive V-Chat 2.0 place pacing (1000..8000 ms, PING every 5th broadcast).
    int place_interval_ms = 1000;
    int place_broadcasts = 0;
    std::chrono::steady_clock::time_point last_place_sent{};
    bool has_sent_place = false;
    bool ping_in_flight = false;
    std::chrono::steady_clock::time_point ping_sent_at{};

    // Outgoing flood pacer (4-line burst, 250ms spacing after burst).
    std::deque<std::chrono::steady_clock::time_point> sent_times;

    std::thread reader_thread;

    int raw_recv(uint8_t* buf, size_t len) {
#ifdef __EMSCRIPTEN__
        (void)buf;
        (void)len;
        return 0;
#else
#ifdef OPENVCHAT_HAS_OPENSSL
        if (ssl) {
            while (!closed.load()) {
                int status;
                {
                    std::lock_guard<std::mutex> guard(tls_mu);
                    ERR_clear_error();
                    const int n = SSL_read(ssl, buf, static_cast<int>(len));
                    if (n > 0) return n;
                    status = SSL_get_error(ssl, n);
                }
                if (!tls_wait(sock, status, Clock::now() + std::chrono::seconds(1))) break;
            }
            return 0;
        }
#endif
        return static_cast<int>(::recv(sock, reinterpret_cast<char*>(buf), static_cast<int>(len), 0));
#endif
    }

    bool raw_send_all(const uint8_t* data, size_t len) {
#ifdef __EMSCRIPTEN__
        if (sock == kInvalidSocket) return false;
        return emscripten_websocket_send_binary(
                   sock, const_cast<uint8_t*>(data), static_cast<uint32_t>(len)) ==
               EMSCRIPTEN_RESULT_SUCCESS;
#else
        size_t sent = 0;
        while (sent < len) {
            int n = 0;
#ifdef OPENVCHAT_HAS_OPENSSL
            if (ssl) {
                std::lock_guard<std::mutex> guard(tls_mu);
                const auto deadline = Clock::now() + std::chrono::seconds(5);
                do {
                    ERR_clear_error();
                    n = SSL_write(ssl, data + sent, static_cast<int>(len - sent));
                    if (n > 0) break;
                    if (!tls_wait(sock, SSL_get_error(ssl, n), deadline)) return false;
                } while (true);
            } else
#endif
            {
                n = static_cast<int>(::send(sock, reinterpret_cast<const char*>(data + sent),
                                            static_cast<int>(len - sent), 0));
            }
            if (n <= 0) return false;
            sent += static_cast<size_t>(n);
        }
        return true;
#endif
    }

    void cleanup_tls() {
#ifdef OPENVCHAT_HAS_OPENSSL
        if (ssl) {
            SSL_free(ssl);
            ssl = nullptr;
        }
        if (ssl_ctx) {
            SSL_CTX_free(ssl_ctx);
            ssl_ctx = nullptr;
        }
#endif
    }
};

IrcSession::IrcSession() : impl_(std::make_unique<Impl>()) {
    static WinsockInit s_wsa;
}

IrcSession::~IrcSession() {
    disconnect();
}

void IrcSession::push_event(ClientEvent ev) {
    std::lock_guard<std::mutex> lk(impl_->mu);
    // Make filtering and gesture activation one decision before the event
    // reaches history, accessibility announcements or the local agent feed.
    if (ev.kind=="said" || ev.kind=="whisper" || ev.kind=="notice" ||
        ev.kind=="action" || ev.kind=="gesture") {
        const auto it = impl_->members.find(vchat::ascii_lower(ev.who));
        if (it != impl_->members.end()) {
            auto& member = it->second;
            if (member.ignored) return;
            if (ev.kind=="gesture") {
                member.last_gesture = member.active_gesture_name = ev.gesture;
                member.gesture_started = std::chrono::steady_clock::now();
                member.gesture_active = true;
            }
        }
    }
    ev.seq = ++impl_->next_seq;
    ev.time_str = now_hms();
    impl_->events.push_back(std::move(ev));
    while (impl_->events.size() > 500) {
        impl_->events.pop_front();
    }
    impl_->cv.notify_all();
}

std::unique_ptr<IrcSession> IrcSession::login_candidate() const {
    auto next = std::make_unique<IrcSession>();
    std::lock_guard<std::mutex> lk(impl_->mu);
    next->impl_->candidate = true;
    next->impl_->events = impl_->events;
    next->impl_->next_seq = impl_->next_seq;
    next->impl_->me = impl_->me;
    next->impl_->world_folder = impl_->world_folder;
    next->on_topic_world = on_topic_world;
    return next;
}

void IrcSession::cancel_login() {
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->cancelled.store(true);
    impl_->cv.notify_all();
}

bool IrcSession::connect(const ConnectParams& params, std::string* err_out) {
    disconnect();

    const std::string requested_nick = params.nick.empty() ? "Vespera" : params.nick;
    if (params.server.empty()) {
        if (err_out) *err_out = "server host is empty";
        return false;
    }
#ifdef __EMSCRIPTEN__
    if (!emscripten_websocket_is_supported()) {
        if (err_out) *err_out = "WebSockets are not supported in this browser";
        return false;
    }
    std::string ws_url = params.server;
    if (ws_url.rfind("ws://", 0) != 0 && ws_url.rfind("wss://", 0) != 0) {
        ws_url = std::string(params.tls ? "wss://" : "ws://") + params.server +
                 ":" + std::to_string(params.port);
    }
    EmscriptenWebSocketCreateAttributes attr;
    emscripten_websocket_init_create_attributes(&attr);
    attr.url = ws_url.c_str();
    attr.protocols = "binary";
    attr.createOnMainThread = EM_TRUE;
    EMSCRIPTEN_WEBSOCKET_T ws = emscripten_websocket_new(&attr);
    if (ws <= 0) {
        if (err_out) *err_out = "could not open WebSocket to " + ws_url;
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->sock = ws;
        impl_->use_tls = params.tls;
        impl_->utf8_chat = params.utf8_chat;
        impl_->server = params.server;
        impl_->port = params.port;
        impl_->nick = impl_->requested_nick = requested_nick;
        impl_->nick_attempt = 0;
        impl_->avatar = params.avatar;
        impl_->worlds_root = params.worlds_root;
        impl_->pending_password = params.password;
        impl_->pending_realname = params.realname;
        impl_->rx_buf.clear();
        impl_->channel.clear();
        impl_->topic_world.clear();
        impl_->last_error.clear();
        impl_->registered = false;
        impl_->joined = false;
        impl_->members.clear();
        impl_->closed.store(false);
    }
    emscripten_websocket_set_onopen_callback(
        ws, this,
        [](int, const EmscriptenWebSocketOpenEvent*, void* ud) -> EM_BOOL {
            auto* self = static_cast<IrcSession*>(ud);
            if (!self->impl_->pending_password.empty()) {
                std::string p = "PASS " + self->impl_->pending_password;
                self->send_raw_line(std::vector<uint8_t>(p.begin(), p.end()), false);
            }
            {
                std::string n = "NICK " + self->impl_->nick;
                self->send_raw_line(std::vector<uint8_t>(n.begin(), n.end()), false);
            }
            {
                std::string u = "USER vchat 0 * :" + self->impl_->pending_realname;
                self->send_raw_line(std::vector<uint8_t>(u.begin(), u.end()), false);
            }
            return EM_TRUE;
        });
    emscripten_websocket_set_onmessage_callback(
        ws, this,
        [](int, const EmscriptenWebSocketMessageEvent* ev, void* ud) -> EM_BOOL {
            auto* self = static_cast<IrcSession*>(ud);
            if (ev && ev->data && ev->numBytes > 0) {
                self->feed_incoming_bytes(ev->data, static_cast<size_t>(ev->numBytes));
            }
            return EM_TRUE;
        });
    emscripten_websocket_set_onclose_callback(
        ws, this,
        [](int, const EmscriptenWebSocketCloseEvent*, void* ud) -> EM_BOOL {
            auto* self = static_cast<IrcSession*>(ud);
            self->impl_->closed.store(true);
            self->impl_->registered = false;
            self->impl_->motd = {};
            self->impl_->joined = false;
            return EM_TRUE;
        });
    return true;
#else
    if (params.tls) {
#ifndef OPENVCHAT_HAS_OPENSSL
        if (err_out) *err_out = "TLS requested, but this build has no OpenSSL support";
        return false;
#endif
    }

    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    const std::string port_str = std::to_string(params.port);
    if (impl_->cancelled.load()) return false;
    const int gai = getaddrinfo(params.server.c_str(), port_str.c_str(), &hints, &res);
    if (gai != 0 || !res) {
        if (err_out) *err_out = "DNS lookup failed for " + params.server;
        return false;
    }

    SocketHandle s = kInvalidSocket;
    for (struct addrinfo* rp = res; rp != nullptr && !impl_->cancelled.load(); rp = rp->ai_next) {
        s = ::socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
        if (s == kInvalidSocket) continue;
        if (impl_->candidate ? dial(s, *rp, params.timeout_ms, impl_->cancelled)
                             : ::connect(s, rp->ai_addr, static_cast<int>(rp->ai_addrlen)) == 0) {
            break;
        }
        close_socket(s);
        s = kInvalidSocket;
    }
    freeaddrinfo(res);

    if (s == kInvalidSocket) {
        if (err_out) *err_out = "could not connect to " + params.server + ":" + port_str;
        return false;
    }

#ifdef OPENVCHAT_HAS_OPENSSL
    if (params.tls) {
        auto fail = [&](const std::string& reason) {
            impl_->cleanup_tls();
            close_socket(s);
            if (err_out) *err_out = reason + " (" + params.server + ")";
            return false;
        };
        impl_->ssl_ctx = SSL_CTX_new(TLS_client_method());
        if (!impl_->ssl_ctx || !tls_trust(impl_->ssl_ctx))
            return fail("Could not initialize TLS trust store");
        impl_->ssl = SSL_new(impl_->ssl_ctx);
        SSL* ssl = impl_->ssl;
        if (!ssl || !tls_nonblocking(s) || SSL_set_fd(ssl, static_cast<int>(s)) != 1)
            return fail("Could not configure TLS socket");
        const char* host = params.server.c_str();
        in6_addr address{};
        if (inet_pton(AF_INET, host, &address) == 1 || inet_pton(AF_INET6, host, &address) == 1) {
            if (X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(ssl), host) != 1)
                return fail("Invalid TLS server address");
        } else if (SSL_set1_host(ssl, host) != 1 || SSL_set_tlsext_host_name(ssl, host) != 1) {
            return fail("Invalid TLS server name");
        }
        const auto deadline = Clock::now() + std::chrono::milliseconds(params.timeout_ms);
        for (;;) {
            ERR_clear_error();
            if (impl_->cancelled.load()) return fail("Cancelled");
            const int result = SSL_connect(ssl);
            if (result == 1) break;
            if (!tls_wait(s, SSL_get_error(ssl, result), deadline)) {
                const long verify = SSL_get_verify_result(ssl);
                if (verify != X509_V_OK)
                    return fail(std::string("TLS certificate rejected: ") + X509_verify_cert_error_string(verify));
                return fail(Clock::now() >= deadline ? "TLS handshake timed out" : "TLS handshake failed");
            }
        }
    }
#endif

    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->sock = s;
        impl_->use_tls = params.tls;
        impl_->utf8_chat = params.utf8_chat;
        impl_->server = params.server;
        impl_->port = params.port;
        impl_->nick = impl_->requested_nick = requested_nick;
        impl_->nick_attempt = 0;
        impl_->avatar = params.avatar;
        impl_->worlds_root = params.worlds_root;
        impl_->channel.clear();
        impl_->topic_world.clear();
        impl_->last_error.clear();
        impl_->registered = false;
        impl_->joined = false;
        impl_->members.clear();
        impl_->place_interval_ms = 1000;
        impl_->place_broadcasts = 0;
        impl_->has_sent_place = false;
        impl_->ping_in_flight = false;
        impl_->closed.store(false);
    }

    if (impl_->cancelled.load()) {
        disconnect();
        return false;
    }
    impl_->reader_thread = std::thread([this]() { read_loop(); });

    if (!params.password.empty()) {
        std::string line = "PASS " + params.password;
        send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), false);
    }
    {
        std::string line = "NICK " + requested_nick;
        send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), false);
    }
    {
        std::string uname;
        // A fast server can already have replied to NICK on the reader thread.
        for (char c : requested_nick) {
            if (std::isalnum(static_cast<unsigned char>(c))) uname.push_back(c);
            if (uname.size() >= 9) break;
        }
        if (uname.empty()) uname = "vchat";
        std::string line = "USER " + uname + " 0 * :" + params.realname;
        send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), false);
    }

    std::unique_lock<std::mutex> lk(impl_->mu);
    const bool ok = impl_->cv.wait_for(
        lk, std::chrono::milliseconds(params.timeout_ms),
        [&]() { return impl_->cancelled.load() || impl_->registered || impl_->closed.load() || !impl_->last_error.empty(); });
    if (impl_->cancelled.load() || !ok || !impl_->registered) {
        const std::string err = impl_->last_error.empty()
            ? (params.server + " did not welcome us within timeout")
            : impl_->last_error;
        lk.unlock();
        disconnect();
        if (err_out) *err_out = err;
        return false;
    }
    return true;
#endif
}

void IrcSession::disconnect(const std::string& quit_msg) {
    if (!impl_->closed.exchange(true)) {
        if (impl_->sock != kInvalidSocket) {
            std::string q = "QUIT :" + clean_chat_line(quit_msg);
            std::vector<uint8_t> bytes(q.begin(), q.end());
            bytes.push_back('\r');
            bytes.push_back('\n');
            std::lock_guard<std::mutex> slk(impl_->send_mu);
            (void)impl_->raw_send_all(bytes.data(), bytes.size());
#ifdef OPENVCHAT_HAS_OPENSSL
            if (impl_->ssl) {
                std::lock_guard<std::mutex> guard(impl_->tls_mu);
                SSL_shutdown(impl_->ssl);
            }
#endif
        }
    }
    if (impl_->sock != kInvalidSocket) {
#ifndef __EMSCRIPTEN__
#  ifdef _WIN32
        ::shutdown(impl_->sock, SD_BOTH);
#  else
        ::shutdown(impl_->sock, SHUT_RDWR);
#  endif
#endif
    }
    impl_->cv.notify_all();
    if (impl_->reader_thread.joinable()) {
        impl_->reader_thread.join();
    }
    {
        std::lock_guard<std::mutex> slk(impl_->send_mu);
        impl_->cleanup_tls();
        close_socket(impl_->sock);
        impl_->sock = kInvalidSocket;
        impl_->sent_times.clear();
    }
    std::lock_guard<std::mutex> lk(impl_->mu);
    impl_->registered = false;
    impl_->joined = false;
    impl_->members.clear();
    impl_->motd = {};
}

bool IrcSession::request_motd() {
    if (!is_connected()) return false;
    // Keep the last notice visible until the server begins its new reply.
    return send_raw_line({'M','O','T','D'});
}

bool IrcSession::valid_nickname(const std::string& nick) {
    if (nick.empty() || nick.size() > 30) return false;
    const auto initial = [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
               (c >= '[' && c <= '`') || (c >= '{' && c <= '}');
    };
    return initial(nick.front()) && std::all_of(nick.begin()+1, nick.end(), [&](unsigned char c) {
        return initial(c) || (c >= '0' && c <= '9') || c == '-';
    });
}

bool IrcSession::request_nickname(const std::string& nickname) {
    if (!is_connected() || !valid_nickname(nickname)) return false;
    // Only the server's NICK acknowledgement changes the local identity.
    const std::string command = "NICK " + nickname;
    return send_raw_line(std::vector<uint8_t>(command.begin(),command.end()));
}

bool IrcSession::send_raw_line(const std::vector<uint8_t>& line, bool pace) {
    std::lock_guard<std::mutex> lk(impl_->send_mu);
    if (impl_->closed.load() || impl_->sock == kInvalidSocket) {
        return false;
    }
    if (pace && impl_->sent_times.size() >= 6) {
        const auto now = std::chrono::steady_clock::now();
        const auto earliest_allowed = impl_->sent_times.front() + std::chrono::milliseconds(1500);
        if (now < earliest_allowed) {
            std::this_thread::sleep_until(earliest_allowed);
        }
    }
    std::vector<uint8_t> wire;
    const size_t n = std::min<size_t>(line.size(), 510);
    wire.reserve(n + 2);
    wire.insert(wire.end(), line.begin(), line.begin() + static_cast<std::ptrdiff_t>(n));
    wire.push_back('\r');
    wire.push_back('\n');
    const bool ok = impl_->raw_send_all(wire.data(), wire.size());
    impl_->sent_times.push_back(std::chrono::steady_clock::now());
    while (impl_->sent_times.size() > 6) {
        impl_->sent_times.pop_front();
    }
    return ok;
}

bool IrcSession::send_vchat(const std::string& target, const std::vector<uint8_t>& payload) {
    const auto ctcp_bytes = vchat::chatproto::ctcp(vchat::chatproto::kCtcpTag, payload);
    const std::string prefix = "PRIVMSG " + target + " :";
    std::vector<uint8_t> line(prefix.begin(), prefix.end());
    line.insert(line.end(), ctcp_bytes.begin(), ctcp_bytes.end());
    return send_raw_line(line, true);
}

uint16_t IrcSession::compute_avatar_extra(const std::string& avatar_file) const {
    const std::string low = vchat::ascii_lower(avatar_file);
    if (low.size() < 4 || low.compare(low.size() - 4, 4, ".vwp") != 0) {
        return 0;
    }
    std::string worlds_root, world_folder;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        worlds_root = impl_->worlds_root;
        world_folder = impl_->world_folder;
    }
    auto found = vchat::worldfolder::find_avatar_file(worlds_root, world_folder, avatar_file);
    if (found) {
        try {
            return vchat::chatproto::avatar_extra(avatar_file, vchat::read_file_bytes(*found));
        } catch (const vchat::FormatError&) {}
    }
    try {
        return vchat::chatproto::avatar_extra(avatar_file, vchat::read_file_bytes(avatar_file));
    } catch (const vchat::FormatError&) {}
    return 0;
}

void IrcSession::announce(const std::string& target_in) {
    std::string target, avatar, cur_nick, cur_channel;
    vchat::chatproto::Place place;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        target = target_in.empty() ? impl_->channel : target_in;
        avatar = impl_->avatar;
        cur_nick = impl_->nick;
        cur_channel = impl_->channel;
        place = impl_->me;
    }
    if (target.empty()) return;

    if (!avatar.empty()) {
        const std::string low = vchat::ascii_lower(avatar);
        const bool is_priv = (low.size() >= 4 && low.compare(low.size() - 4, 4, ".vwp") == 0);
        vchat::chatproto::AvatarNote note;
        note.file = avatar;
        note.address = 0;
        note.extra = compute_avatar_extra(avatar);
        note.is_private = is_priv;
        send_vchat(target, vchat::chatproto::encode_avatar(note, cur_nick, cur_channel));
    }
    send_vchat(target, vchat::chatproto::encode_place(place));
}

bool IrcSession::join(const std::string& chan_in, int timeout_ms, std::string* err_out) {
    if (impl_->cancelled.load() || impl_->closed.load()) {
        if (err_out) *err_out = "not connected";
        return false;
    }
    std::string chan = chan_in;
    if (chan.empty()) {
        if (err_out) *err_out = "channel name is empty";
        return false;
    }
    if (chan[0] != '#' && chan[0] != '&' && chan[0] != '%' && chan[0] != '+') {
        chan = "#" + chan;
    }

    std::string old_chan;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->joined) {
            // Servers need not acknowledge another JOIN for a channel we
            // already occupy. Do not lose our joined state waiting for it.
            if (vchat::ascii_lower(impl_->channel) == vchat::ascii_lower(chan)) return true;
            old_chan = impl_->channel;
        }
        impl_->joined = false;
        impl_->topic_world.clear();
    }
#ifdef __EMSCRIPTEN__
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->pending_channel = chan;
        if (!impl_->registered) {
            return true;
        }
    }
    {
        std::string j = "JOIN " + chan;
        send_raw_line(std::vector<uint8_t>(j.begin(), j.end()), false);
    }
    (void)timeout_ms;
    return true;
#else
    if (!old_chan.empty()) {
        std::string part = "PART " + old_chan;
        send_raw_line(std::vector<uint8_t>(part.begin(), part.end()), false);
    }
    {
        std::string j = "JOIN " + chan;
        send_raw_line(std::vector<uint8_t>(j.begin(), j.end()), false);
    }

    std::unique_lock<std::mutex> lk(impl_->mu);
    const bool ok = impl_->cv.wait_for(
        lk, std::chrono::milliseconds(timeout_ms),
        [&]() {
            return (impl_->joined && vchat::ascii_lower(impl_->channel) == vchat::ascii_lower(chan))
                   || impl_->cancelled.load() || impl_->closed.load();
        });
    if (impl_->cancelled.load() || !ok || !impl_->joined) {
        if (err_out) *err_out = "could not join " + chan;
        return false;
    }
    lk.unlock();

    announce();
    ClientEvent ev;
    ev.kind = "joined";
    ev.channel = chan;
    push_event(std::move(ev));
    return true;
#endif
}

void IrcSession::leave_channel() {
    std::string ch;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (!impl_->joined) return;
        ch = impl_->channel;
        impl_->joined = false;
        impl_->members.clear();
    }
    if (!ch.empty()) {
        std::string line = "PART " + ch;
        send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), false);
    }
}

bool IrcSession::set_ignored(const std::string& nick, bool ignored) {
    std::lock_guard<std::mutex> lk(impl_->mu);
    if (!impl_->joined || impl_->closed.load()) return false;
    const auto it = impl_->members.find(vchat::ascii_lower(nick));
    if (it == impl_->members.end()) return false;
    it->second.ignored = ignored;
    if (ignored) it->second.gesture_active = false;
    return true;
}

bool IrcSession::say(const std::string& text) {
    std::string ch, me_nick;
    bool allow_utf8 = true;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->closed.load() || !impl_->joined) return false;
        ch = impl_->channel;
        me_nick = impl_->nick;
        allow_utf8 = impl_->utf8_chat;
    }
    const std::string clean = clean_chat_line(text);
    const std::string wire_text = encode_outgoing_text(clean, allow_utf8);
    for (size_t i = 0; i < wire_text.size(); i += 400) {
        std::string line = "PRIVMSG " + ch + " :" + wire_text.substr(i, 400);
        if (!send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), true)) return false;
    }
    ClientEvent ev;
    ev.kind = "said";
    ev.who = me_nick;
    ev.channel = ch;
    ev.text = clean;
    push_event(std::move(ev));
    return true;
}

bool IrcSession::whisper(const std::string& target_nick, const std::string& text) {
    bool allow_utf8 = true;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->closed.load()) return false;
        allow_utf8 = impl_->utf8_chat;
    }
    const std::string clean = clean_chat_line(text);
    const std::string wire_text = encode_outgoing_text(clean, allow_utf8);
    std::string line = "PRIVMSG " + target_nick + " :" + wire_text.substr(0, 400);
    if (!send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), true)) return false;
    ClientEvent ev;
    ev.kind = "whispered";
    ev.to = target_nick;
    ev.text = clean;
    push_event(std::move(ev));
    return true;
}

bool IrcSession::send_gesture(const std::string& gesture_name) {
    const auto action = vchat::chatproto::gesture_action(gesture_name);
    if (!action.has_value()) return false;
    std::string ch, me_nick;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->closed.load() || !impl_->joined) return false;
        ch = impl_->channel;
        me_nick = impl_->nick;
    }
    std::string line = "PRIVMSG " + ch + " :\x01" "ACTION " + *action + "\x01";
    if (!send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), true)) return false;
    ClientEvent ev;
    ev.kind = "gesture";
    ev.who = me_nick;
    ev.gesture = *action;
    push_event(std::move(ev));
    return true;
}

bool IrcSession::send_action(const std::string& action_text) {
    std::string ch, me_nick;
    bool allow_utf8 = true;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->closed.load() || !impl_->joined) return false;
        ch = impl_->channel;
        me_nick = impl_->nick;
        allow_utf8 = impl_->utf8_chat;
    }
    const std::string clean = clean_chat_line(action_text);
    const std::string wire = encode_outgoing_text(clean, allow_utf8);
    std::string line = "PRIVMSG " + ch + " :\x01" "ACTION " + wire.substr(0, 400) + "\x01";
    if (!send_raw_line(std::vector<uint8_t>(line.begin(), line.end()), true)) return false;
    ClientEvent ev;
    ev.kind = "action";
    ev.who = me_nick;
    ev.text = clean;
    push_event(std::move(ev));
    return true;
}

void IrcSession::set_avatar(const std::string& avatar_file, const std::string& world_folder) {
    bool joined = false;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->avatar = avatar_file;
        if (!world_folder.empty()) impl_->world_folder = world_folder;
        joined = impl_->joined;
    }
    if (joined) {
        announce();
    }
}

void IrcSession::update_place(const vchat::chatproto::Place& place, bool force) {
    std::string ch, srv;
    bool should_send = false;
    bool send_ping = false;
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        const bool moved = (std::fabs(place.x - impl_->me.x) > 0.02f ||
                            std::fabs(place.y - impl_->me.y) > 0.02f ||
                            std::fabs(place.z - impl_->me.z) > 0.02f ||
                            place.heading != impl_->me.heading);
        impl_->me = place;
        if (!impl_->joined || impl_->closed.load()) return;

        const auto elapsed = impl_->has_sent_place
            ? std::chrono::duration_cast<std::chrono::milliseconds>(now - impl_->last_place_sent).count()
            : 100000;
        if (force || (moved && elapsed >= impl_->place_interval_ms)) {
            should_send = true;
            ch = impl_->channel;
            srv = impl_->server;
            impl_->last_place_sent = now;
            impl_->has_sent_place = true;
            impl_->place_broadcasts++;
            if ((impl_->place_broadcasts % 5 == 0 || impl_->place_interval_ms >= 8000) && !impl_->ping_in_flight) {
                send_ping = true;
                impl_->ping_in_flight = true;
                impl_->ping_sent_at = now;
            }
        }
    }
    if (should_send) {
        send_vchat(ch, vchat::chatproto::encode_place(place));
        if (send_ping && !srv.empty()) {
            std::string ping = "PING " + srv;
            send_raw_line(std::vector<uint8_t>(ping.begin(), ping.end()), false);
        }
    }
}

void IrcSession::feed_incoming_bytes(const uint8_t* data, size_t len) {
    impl_->rx_buf.insert(impl_->rx_buf.end(), data, data + len);
    while (true) {
        auto it = std::find(impl_->rx_buf.begin(), impl_->rx_buf.end(), static_cast<uint8_t>('\n'));
        if (it == impl_->rx_buf.end()) break;
        std::vector<uint8_t> line(impl_->rx_buf.begin(), it);
        impl_->rx_buf.erase(impl_->rx_buf.begin(), it + 1);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (!line.empty()) {
            handle_line(line);
        }
    }
}

void IrcSession::read_loop() {
#ifdef __EMSCRIPTEN__
    return;
#else
    uint8_t chunk[4096];
    impl_->rx_buf.clear();
    while (!impl_->closed.load()) {
        const int n = impl_->raw_recv(chunk, sizeof(chunk));
        if (n <= 0) break;
        feed_incoming_bytes(chunk, static_cast<size_t>(n));
    }
    const bool was_closed = impl_->closed.exchange(true);
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->joined = false;
        impl_->registered = false;
        impl_->motd = {};
    }
    impl_->cv.notify_all();
    if (!was_closed) {
        ClientEvent ev;
        ev.kind = "disconnected";
        ev.text = impl_->last_error.empty() ? "server closed connection" : impl_->last_error;
        push_event(std::move(ev));
    }
#endif
}

void IrcSession::handle_line(const std::vector<uint8_t>& line) {
    size_t pos = 0;
    std::string sender_nick;
    if (!line.empty() && line[0] == ':') {
        size_t sp = 1;
        while (sp < line.size() && line[sp] != ' ') ++sp;
        std::string prefix(reinterpret_cast<const char*>(line.data() + 1), sp - 1);
        const size_t bang = prefix.find('!');
        sender_nick = (bang != std::string::npos) ? prefix.substr(0, bang) : prefix;
        pos = (sp < line.size()) ? sp + 1 : line.size();
    }

    std::vector<std::vector<uint8_t>> params;
    while (pos < line.size()) {
        while (pos < line.size() && line[pos] == ' ') ++pos;
        if (pos >= line.size()) break;
        if (line[pos] == ':') {
            params.emplace_back(line.begin() + static_cast<std::ptrdiff_t>(pos + 1), line.end());
            break;
        }
        size_t end = pos;
        while (end < line.size() && line[end] != ' ') ++end;
        params.emplace_back(line.begin() + static_cast<std::ptrdiff_t>(pos),
                            line.begin() + static_cast<std::ptrdiff_t>(end));
        pos = end;
    }
    if (params.empty()) return;

    std::string cmd(reinterpret_cast<const char*>(params[0].data()), params[0].size());
    for (char& c : cmd) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }

    auto param_str = [&](size_t idx) -> std::string {
        if (idx >= params.size()) return {};
        return decode_incoming_text(params[idx].data(), params[idx].size());
    };

    if (cmd == "PING") {
        std::vector<uint8_t> pong = {'P', 'O', 'N', 'G', ' ', ':'};
        if (params.size() > 1) {
            pong.insert(pong.end(), params.back().begin(), params.back().end());
        }
        send_raw_line(pong, false);
    } else if (cmd == "PONG") {
        // V-Chat 2.0 adaptive place interval update (0x004188ff).
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->ping_in_flight) {
            impl_->ping_in_flight = false;
            const int rtt = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - impl_->ping_sent_at).count());
            int next = (rtt < impl_->place_interval_ms) ? rtt : (impl_->place_interval_ms + rtt) / 2;
            impl_->place_interval_ms = std::clamp(next, 1000, 8000);
        }
    } else if (cmd == "001") {
        std::string auto_join;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            if (params.size() > 1) impl_->nick = param_str(1);
            impl_->registered = true;
            auto_join = impl_->pending_channel;
            impl_->cv.notify_all();
        }
#ifdef __EMSCRIPTEN__
        if (!auto_join.empty()) {
            std::string j = "JOIN " + auto_join;
            send_raw_line(std::vector<uint8_t>(j.begin(), j.end()), false);
        }
#else
        (void)auto_join;
#endif
    } else if (cmd == "375" || cmd == "372" || cmd == "376" || cmd == "422") {
        using State = MessageOfTheDay::State;
        const auto text = params.size() > 2 ? motd_text(param_str(params.size()-1)) : std::string{};
        std::lock_guard<std::mutex> lk(impl_->mu);
        auto& motd = impl_->motd;
        if (cmd == "375" || cmd == "422" || motd.state != State::Receiving) motd = {};
        motd.state = State::Receiving;
        // Bound the snapshot even on servers with no end marker. Never split
        // a UTF-8 code point, and keep the final status when lines overflow.
        const bool fits = text.size() <= 4096;
        if (cmd == "372") {
            if (!motd.truncated && fits && motd.lines < 256 && motd.text.size()+text.size()+1 <= 65536) {
                if (motd.lines++) motd.text += '\n';
                motd.text += text;
            } else motd.truncated = true;
        } else {
            if (fits) (cmd == "375" ? motd.heading : motd.footer) = text;
            else motd.truncated = true;
            if (cmd == "376") motd.state = State::Complete;
            if (cmd == "422") motd.state = State::Missing;
        }
    } else if (cmd == "433" || cmd == "432" || cmd == "436" || cmd == "438") {
        std::string new_nick, failure;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            if (!impl_->registered) {
                if (!impl_->last_error.empty()) return;
                // Retry collisions only. Reserve the suffix *before* clipping
                // the original name, and skip a suffix it already ends in.
                const auto& original = impl_->requested_nick;
                if ((cmd == "433" || cmd == "436") && valid_nickname(original)) {
                    while (impl_->nick_attempt < 3) {
                        ++impl_->nick_attempt;
                        const auto suffix = impl_->nick_attempt == 1 && original.size() < 30
                            ? std::string("_") : "_" + std::to_string(impl_->nick_attempt);
                        auto candidate = original.substr(0, 30 - suffix.size()) + suffix;
                        if (candidate == original) continue;
                        impl_->nick = new_nick = std::move(candidate);
                        break;
                    }
                }
                if (new_nick.empty()) {
                    failure = cmd == "438" ? "Nickname changes are limited. Please try again later."
                        : "Nickname unavailable. Choose another nickname and reconnect.";
                    impl_->last_error = failure;
                    impl_->cv.notify_all();
                }
            }
        }
        if (!new_nick.empty()) {
            std::string l = "NICK " + new_nick;
            send_raw_line(std::vector<uint8_t>(l.begin(), l.end()), false);
        } else if (!failure.empty()) {
#ifdef __EMSCRIPTEN__
            // Native connect() returns the error to its caller. The browser
            // handshake is asynchronous and must report the failure here.
            ClientEvent ev;
            ev.kind = "error";
            ev.text = failure;
            push_event(std::move(ev));
            emscripten_websocket_close(impl_->sock, 1000, "Nickname unavailable");
#endif
        } else {
            ClientEvent ev;
            ev.kind = "error";
            ev.text = "Nickname unchanged. " + (params.size() > 2 ? param_str(params.size()-1) : "Server declined the change.");
            push_event(std::move(ev));
        }
    } else if (cmd == "ERROR") {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->last_error = params.size() > 1 ? param_str(params.size() - 1) : "server error";
        impl_->cv.notify_all();
    } else if (cmd == "JOIN" && params.size() > 1) {
        const std::string chan = param_str(1);
        bool is_me = false;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            is_me = (vchat::ascii_lower(sender_nick) == vchat::ascii_lower(impl_->nick));
            if (is_me) {
                if (vchat::ascii_lower(impl_->channel) != vchat::ascii_lower(chan)) {
                    impl_->members.clear();
                }
                impl_->channel = chan;
                impl_->joined = true;
                impl_->cv.notify_all();
            } else {
                RemoteMember m;
                m.nick = sender_nick;
                impl_->members[vchat::ascii_lower(sender_nick)] = std::move(m);
            }
        }
        if (!is_me) {
            ClientEvent ev;
            ev.kind = "arrived";
            ev.who = sender_nick;
            ev.channel = chan;
            push_event(std::move(ev));
            // Tell newcomer our avatar and place directly, matching V-Chat 2.0.
            announce(sender_nick);
        }
    } else if (cmd == "353" && params.size() >= 5) {
        const std::string names = param_str(params.size() - 1);
        std::lock_guard<std::mutex> lk(impl_->mu);
        size_t i = 0;
        while (i < names.size()) {
            while (i < names.size() && names[i] == ' ') ++i;
            size_t j = i;
            while (j < names.size() && names[j] != ' ') ++j;
            std::string n = names.substr(i, j - i);
            while (!n.empty() && std::strchr("@+%&~.", n[0]) != nullptr) {
                n.erase(n.begin());
            }
            if (!n.empty() && vchat::ascii_lower(n) != vchat::ascii_lower(impl_->nick)) {
                const std::string key = vchat::ascii_lower(n);
                if (impl_->members.find(key) == impl_->members.end()) {
                    RemoteMember m;
                    m.nick = n;
                    impl_->members.emplace(key, std::move(m));
                }
            }
            i = j;
        }
    } else if ((cmd == "PART" || cmd == "KICK") && params.size() > 1) {
        const std::string chan = param_str(1);
        const std::string who = (cmd == "KICK" && params.size() > 2) ? param_str(2) : sender_nick;
        bool is_me = false;
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            is_me = (vchat::ascii_lower(who) == vchat::ascii_lower(impl_->nick));
            if (is_me) {
                impl_->joined = false;
                impl_->members.clear();
                impl_->cv.notify_all();
            } else {
                impl_->members.erase(vchat::ascii_lower(who));
            }
        }
        ClientEvent ev;
        ev.kind = "left";
        ev.who = is_me ? "" : who;
        ev.channel = chan;
        push_event(std::move(ev));
    } else if (cmd == "QUIT") {
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            impl_->members.erase(vchat::ascii_lower(sender_nick));
        }
        ClientEvent ev;
        ev.kind = "left";
        ev.who = sender_nick;
        ev.text = params.size() > 1 ? param_str(params.size() - 1) : "";
        push_event(std::move(ev));
    } else if (cmd == "NICK" && params.size() > 1) {
        const std::string new_nick = param_str(params.size() - 1);
        {
            std::lock_guard<std::mutex> lk(impl_->mu);
            const std::string old_key = vchat::ascii_lower(sender_nick);
            if (old_key == vchat::ascii_lower(impl_->nick)) {
                impl_->nick = new_nick;
            } else {
                auto it = impl_->members.find(old_key);
                if (it != impl_->members.end()) {
                    RemoteMember m = std::move(it->second);
                    m.nick = new_nick;
                    impl_->members.erase(it);
                    impl_->members[vchat::ascii_lower(new_nick)] = std::move(m);
                }
            }
        }
        ClientEvent ev;
        ev.kind = "renamed";
        ev.who = sender_nick;
        ev.text = new_nick;
        push_event(std::move(ev));
    } else if ((cmd == "332" || cmd == "TOPIC") && params.size() >= 3) {
        const std::string topic = param_str(params.size() - 1);
        if (auto wname = vchat::chatproto::topic_world(topic)) {
            bool changed = false;
            {
                std::lock_guard<std::mutex> lk(impl_->mu);
                if (vchat::ascii_lower(impl_->topic_world) != vchat::ascii_lower(*wname)) {
                    impl_->topic_world = *wname;
                    changed = true;
                }
            }
            if (changed) {
                ClientEvent ev;
                ev.kind = "world";
                ev.world = *wname;
                ev.text = "Channel topic selects world " + *wname;
                push_event(std::move(ev));
                if (on_topic_world) {
                    on_topic_world(*wname);
                }
            }
        }
    } else if ((cmd == "PRIVMSG" || cmd == "NOTICE") && params.size() >= 3) {
        handle_privmsg(sender_nick, param_str(1), params[2], cmd == "NOTICE");
    } else if (cmd == "404" || cmd == "473" || cmd == "474" || cmd == "475" || cmd == "471" || cmd == "403") {
        ClientEvent ev;
        ev.kind = "refused";
        ev.text = params.size() > 1 ? param_str(params.size() - 1) : cmd;
        push_event(std::move(ev));
    }
}

void IrcSession::handle_privmsg(const std::string& sender, const std::string& target,
                                const std::vector<uint8_t>& body, bool is_notice) {
    const bool to_me = target.empty() || (std::strchr("#&%+", target[0]) == nullptr);
    const auto ctcp_msg = vchat::chatproto::split_ctcp(body);
    if (ctcp_msg.has_value()) {
        if (ctcp_msg->tag == vchat::chatproto::kCtcpTag) {
            std::string chan_ctx;
            {
                std::lock_guard<std::mutex> lk(impl_->mu);
                chan_ctx = to_me ? impl_->channel : target;
                if (sender.empty() || vchat::ascii_lower(sender) == vchat::ascii_lower(impl_->nick)) {
                    return;
                }
            }
            const auto decoded = vchat::chatproto::decode(ctcp_msg->data, sender, chan_ctx);
            if (!decoded.has_value()) return;

            bool first_appearance = false;
            vchat::chatproto::Place appeared_place{};
            {
                std::lock_guard<std::mutex> lk(impl_->mu);
                const std::string key = vchat::ascii_lower(sender);
                auto& m = impl_->members[key];
                if (m.nick.empty()) m.nick = sender;
                m.uses_vchat = true;
                if (std::holds_alternative<vchat::chatproto::Place>(*decoded)) {
                    const auto& p = std::get<vchat::chatproto::Place>(*decoded);
                    first_appearance = !m.place.has_value();
                    m.place = p;
                    appeared_place = p;
                } else {
                    const auto& av = std::get<vchat::chatproto::AvatarNote>(*decoded);
                    m.avatar_private = av.is_private;
                    if (!av.file.empty()) {
                        m.avatar_file = av.file;
                    } else if (av.is_private) {
                        m.avatar_file = "Default.png";
                    }
                }
            }
            if (first_appearance) {
                ClientEvent ev;
                ev.kind = "appeared";
                ev.who = sender;
                ev.x = appeared_place.x;
                ev.y = appeared_place.y;
                ev.z = appeared_place.z;
                ev.has_pos = true;
                push_event(std::move(ev));
            }
        } else if (ctcp_msg->tag == "ACTION") {
            const std::string words = decode_incoming_text(ctcp_msg->data.data(), ctcp_msg->data.size());
            bool is_gesture = false;
            for (const char* act : vchat::chatproto::kGestureActions) {
                if (words == act) {
                    is_gesture = true;
                    break;
                }
            }
            if (is_gesture) {
                ClientEvent ev;
                ev.kind = "gesture";
                ev.who = sender;
                ev.gesture = words;
                push_event(std::move(ev));
            } else {
                ClientEvent ev;
                ev.kind = "action";
                ev.who = sender;
                ev.text = words;
                push_event(std::move(ev));
            }
        } else if (ctcp_msg->tag == "VERSION" && !is_notice) {
            std::string rep = "NOTICE " + sender + " :\x01" "VERSION OpenVChat SDL3 Client (V-Chat 2.0 protocol)\x01";
            send_raw_line(std::vector<uint8_t>(rep.begin(), rep.end()), false);
        } else if (ctcp_msg->tag == "PING" && !is_notice) {
            auto c = vchat::chatproto::ctcp("PING", ctcp_msg->data);
            std::string pre = "NOTICE " + sender + " :";
            std::vector<uint8_t> rep(pre.begin(), pre.end());
            rep.insert(rep.end(), c.begin(), c.end());
            send_raw_line(rep, false);
        }
        return;
    }

    const std::string said = decode_incoming_text(body.data(), body.size());
    ClientEvent ev;
    if (is_notice) {
        ev.kind = "notice";
        ev.who = sender.empty() ? impl_->server : sender;
    } else if (to_me) {
        ev.kind = "whisper";
        ev.who = sender;
    } else {
        ev.kind = "said";
        ev.who = sender;
        ev.channel = target;
    }
    ev.text = said;
    push_event(std::move(ev));
}

bool IrcSession::is_connected() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->registered && !impl_->closed.load();
}

bool IrcSession::is_joined() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->joined && !impl_->closed.load();
}

std::string IrcSession::nick() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->nick;
}

MessageOfTheDay IrcSession::message_of_the_day() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->motd;
}

std::string IrcSession::server() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->server;
}

int IrcSession::port() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->port;
}

std::string IrcSession::channel() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->joined && !impl_->closed.load() ? impl_->channel : std::string{};
}

std::string IrcSession::topic_world_name() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->topic_world;
}

std::string IrcSession::avatar_file() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->avatar;
}

vchat::chatproto::Place IrcSession::my_place() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->me;
}

std::vector<RemoteMember> IrcSession::members() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    std::vector<RemoteMember> out;
    out.reserve(impl_->members.size());
    for (const auto& [_, m] : impl_->members) {
        out.push_back(m);
    }
    std::sort(out.begin(), out.end(), [](const RemoteMember& a, const RemoteMember& b) {
        return vchat::ascii_lower(a.nick) < vchat::ascii_lower(b.nick);
    });
    return out;
}

std::vector<ClientEvent> IrcSession::events_since(uint64_t after_seq) const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    std::vector<ClientEvent> out;
    for (const auto& ev : impl_->events) {
        if (ev.seq > after_seq) out.push_back(ev);
    }
    return out;
}

uint64_t IrcSession::latest_event_seq() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->next_seq;
}

} // namespace openvchat
