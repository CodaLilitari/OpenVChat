// OpenVChat SDL3 Client — Lane C loopback HTTP/JSON agent bridge implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "agent_bridge.hpp"
#include "renderer.hpp"
#include "vchat/binary.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <winsock2.h>
#  include <ws2tcpip.h>
   using SockFd = SOCKET;
   constexpr SockFd kBadSock = INVALID_SOCKET;
#  define CLOSE_SOCK(s) closesocket(static_cast<SOCKET>(s))
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/socket.h>
#  include <unistd.h>
   using SockFd = int;
   constexpr SockFd kBadSock = -1;
#  define CLOSE_SOCK(s) ::close(static_cast<int>(s))
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace openvchat {

namespace {

bool send_all_bytes(SockFd fd, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const int n = static_cast<int>(::send(
            fd, reinterpret_cast<const char*>(data + sent), static_cast<int>(len - sent), 0));
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

void send_http_response(SockFd fd, int code, const char* status, const char* ctype,
                        const uint8_t* body, size_t body_len) {
    char hdr[512];
    const int n = std::snprintf(
        hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "Connection: close\r\n\r\n",
        code, status, ctype, body_len);
    send_all_bytes(fd, reinterpret_cast<const uint8_t*>(hdr), static_cast<size_t>(n));
    if (body && body_len > 0) {
        send_all_bytes(fd, body, body_len);
    }
}

void send_http_json(SockFd fd, int code, const std::string& json) {
    const char* st = (code == 200) ? "OK" : (code == 400 ? "Bad Request" :
                     (code == 401 ? "Unauthorized" : (code == 404 ? "Not Found" : "Error")));
    send_http_response(fd, code, st, "application/json; charset=utf-8",
                       reinterpret_cast<const uint8_t*>(json.data()), json.size());
}

} // namespace

AgentBridge::~AgentBridge() {
    stop();
}

bool AgentBridge::start(int port, const std::string& bearer_token) {
    stop();
#ifdef __EMSCRIPTEN__
    (void)port;
    (void)bearer_token;
    return false;
#else
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    token_ = bearer_token;
    SockFd s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == kBadSock) return false;

    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        ::listen(s, 8) != 0) {
        CLOSE_SOCK(s);
        return false;
    }

    sockaddr_in bound{};
    socklen_t blen = sizeof(bound);
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &blen) == 0) {
        bound_port_ = ntohs(bound.sin_port);
    } else {
        bound_port_ = port;
    }

    listen_fd_ = static_cast<intptr_t>(s);
    running_.store(true);
    thread_ = std::thread([this]() { accept_loop(); });
    return true;
#endif
}

void AgentBridge::stop() {
    if (running_.exchange(false)) {
        if (listen_fd_ != -1) {
#ifdef _WIN32
            ::shutdown(static_cast<SOCKET>(listen_fd_), SD_BOTH);
#else
            ::shutdown(static_cast<int>(listen_fd_), SHUT_RDWR);
#endif
            CLOSE_SOCK(listen_fd_);
            listen_fd_ = -1;
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }
    // Wake any pending commands
    std::lock_guard<std::mutex> lk(cmd_mu_);
    while (!cmd_queue_.empty()) {
        auto c = cmd_queue_.front();
        cmd_queue_.pop();
        std::lock_guard<std::mutex> clk(c->mu);
        c->done = true;
        c->status_code = 503;
        c->response_json = "{\"error\":\"client shutting down\"}";
        c->cv.notify_all();
    }
}

void AgentBridge::publish_state(const std::string& state_json,
                                const uint8_t* rgba, int width, int height) {
    std::lock_guard<std::mutex> lk(state_mu_);
    latest_state_json_ = state_json;
    if (rgba && width > 0 && height > 0) {
        const size_t n = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
        latest_rgba_.assign(rgba, rgba + n);
        latest_w_ = width;
        latest_h_ = height;
    }
}

void AgentBridge::poll_commands(const std::function<void(const std::string&, int&, std::string&)>& handler) {
    std::queue<std::shared_ptr<AgentCommand>> local;
    {
        std::lock_guard<std::mutex> lk(cmd_mu_);
        std::swap(local, cmd_queue_);
    }
    while (!local.empty()) {
        auto cmd = local.front();
        local.pop();
        int code = 200;
        std::string resp = "{\"ok\":true}";
        handler(cmd->body_json, code, resp);
        {
            std::lock_guard<std::mutex> clk(cmd->mu);
            cmd->status_code = code;
            cmd->response_json = std::move(resp);
            cmd->done = true;
        }
        cmd->cv.notify_all();
    }
}

void AgentBridge::accept_loop() {
    while (running_.load()) {
        sockaddr_in peer{};
        socklen_t plen = sizeof(peer);
        SockFd c = ::accept(static_cast<SockFd>(listen_fd_), reinterpret_cast<sockaddr*>(&peer), &plen);
        if (c == kBadSock) {
            if (!running_.load()) break;
            continue;
        }
        handle_client(static_cast<intptr_t>(c));
        CLOSE_SOCK(c);
    }
}

void AgentBridge::handle_client(intptr_t client_fd) {
    SockFd fd = static_cast<SockFd>(client_fd);
    std::string req;
    char buf[4096];
    size_t header_end = std::string::npos;
    size_t content_length = 0;

    while (req.size() < 262144) {
        const int n = static_cast<int>(::recv(fd, buf, sizeof(buf), 0));
        if (n <= 0) break;
        req.append(buf, static_cast<size_t>(n));
        if (header_end == std::string::npos) {
            header_end = req.find("\r\n\r\n");
            if (header_end != std::string::npos) {
                const std::string low_hdr = vchat::ascii_lower(req.substr(0, header_end));
                const size_t cl = low_hdr.find("content-length:");
                if (cl != std::string::npos) {
                    content_length = static_cast<size_t>(std::strtoull(low_hdr.c_str() + cl + 15, nullptr, 10));
                }
            }
        }
        if (header_end != std::string::npos && req.size() >= header_end + 4 + content_length) {
            break;
        }
    }

    if (header_end == std::string::npos) return;
    const std::string hdrs = req.substr(0, header_end);
    const std::string body = req.substr(header_end + 4, content_length);

    // Parse request line
    const size_t eol = hdrs.find("\r\n");
    const std::string line0 = (eol == std::string::npos) ? hdrs : hdrs.substr(0, eol);
    const size_t sp1 = line0.find(' ');
    const size_t sp2 = (sp1 != std::string::npos) ? line0.find(' ', sp1 + 1) : std::string::npos;
    if (sp1 == std::string::npos || sp2 == std::string::npos) {
        send_http_json(fd, 400, "{\"error\":\"bad request\"}");
        return;
    }
    const std::string method = line0.substr(0, sp1);
    const std::string target = line0.substr(sp1 + 1, sp2 - sp1 - 1);
    const size_t qm = target.find('?');
    const std::string path = (qm == std::string::npos) ? target : target.substr(0, qm);

    // Optional bearer token check
    if (!token_.empty()) {
        const std::string expected = "authorization: bearer " + token_;
        if (vchat::ascii_lower(hdrs).find(vchat::ascii_lower(expected)) == std::string::npos) {
            send_http_json(fd, 401, "{\"error\":\"unauthorized\"}");
            return;
        }
    }

    if (method == "GET" && (path == "/health" || path == "/state")) {
        std::string json;
        {
            std::lock_guard<std::mutex> lk(state_mu_);
            json = latest_state_json_;
        }
        send_http_json(fd, 200, json);
        return;
    }

    if (method == "GET" && path == "/frame.png") {
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        {
            std::lock_guard<std::mutex> lk(state_mu_);
            rgba = latest_rgba_;
            w = latest_w_;
            h = latest_h_;
        }
        if (rgba.empty() || w <= 0 || h <= 0) {
            send_http_json(fd, 404, "{\"error\":\"no rendered frame yet\"}");
            return;
        }
        const auto png = encode_rgba_png(rgba.data(), w, h);
        send_http_response(fd, 200, "OK", "image/png", png.data(), png.size());
        return;
    }

    if (method == "POST" && path == "/cmd") {
        auto cmd = std::make_shared<AgentCommand>();
        cmd->body_json = body;
        {
            std::lock_guard<std::mutex> lk(cmd_mu_);
            cmd_queue_.push(cmd);
        }
        std::unique_lock<std::mutex> clk(cmd->mu);
        const bool ok = cmd->cv.wait_for(clk, std::chrono::seconds(20), [&]() { return cmd->done; });
        if (!ok) {
            send_http_json(fd, 504, "{\"error\":\"command timed out\"}");
        } else {
            send_http_json(fd, cmd->status_code, cmd->response_json);
        }
        return;
    }

    send_http_json(fd, 404, "{\"error\":\"not found\"}");
}

std::string AgentBridge::json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\b') out += "\\b";
        else if (c == '\f') out += "\\f";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20u) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string AgentBridge::json_get_string(const std::string& json, const std::string& key) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != '"') return {};
    ++pos;
    std::string out;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            ++pos;
            const char esc = json[pos++];
            if (esc == 'n') out.push_back('\n');
            else if (esc == 'r') out.push_back('\r');
            else if (esc == 't') out.push_back('\t');
            else out.push_back(esc);
        } else {
            out.push_back(json[pos++]);
        }
    }
    return out;
}

bool AgentBridge::json_get_double(const std::string& json, const std::string& key, double& out) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size()) return false;
    char* end = nullptr;
    const double val = std::strtod(json.c_str() + pos, &end);
    if (end == json.c_str() + pos) return false;
    out = val;
    return true;
}

bool AgentBridge::json_get_bool(const std::string& json, const std::string& key, bool& out) {
    const std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (json.compare(pos, 4, "true") == 0) { out = true; return true; }
    if (json.compare(pos, 5, "false") == 0) { out = false; return true; }
    return false;
}

} // namespace openvchat
