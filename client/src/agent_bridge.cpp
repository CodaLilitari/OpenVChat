// OpenVChat SDL3 Client — Lane C loopback HTTP/JSON agent bridge implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "agent_bridge.hpp"

#include "net_util.hpp"
#include "renderer.hpp"
#include "text.hpp"
#include "vchat/binary.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>

namespace openvchat {

#ifndef __EMSCRIPTEN__
namespace {

using Clock = std::chrono::steady_clock;

constexpr size_t kMaxHeaderBytes = 16 * 1024;
constexpr size_t kMaxBodyBytes = 256 * 1024;
constexpr size_t kMaxCallers = 16;
constexpr auto kRequestTime = std::chrono::seconds(10);
constexpr auto kAnswerTime = std::chrono::seconds(30);
constexpr auto kCommandTime = std::chrono::seconds(20);

const char* status_text(int code) {
    switch (code) {
        case 200: return "OK";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Content Too Large";
        case 415: return "Unsupported Media Type";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default: return "Error";
    }
}

std::string error_json(const std::string& problem) {
    return "{\"error\":\"" + text::json_escape(problem) + "\"}";
}

// "127.0.0.1:9123" and "[::1]:9123" without the port.
std::string host_of(const std::string& authority) {
    if (!authority.empty() && authority[0] == '[') return authority.substr(0, authority.find(']') + 1);
    return authority.substr(0, authority.find(':'));
}

bool is_this_computer(const std::string& authority) {
    const std::string host = vchat::ascii_lower(host_of(authority));
    return host == "127.0.0.1" || host == "localhost" || host == "[::1]";
}

bool same_secret(const std::string& a, const std::string& b) {
    unsigned char diff = a.size() == b.size() ? 0 : 1;
    for (size_t i = 0; i < b.size(); ++i) {
        diff = static_cast<unsigned char>(diff | (static_cast<unsigned char>(i < a.size() ? a[i] : 0) ^
                                                  static_cast<unsigned char>(b[i])));
    }
    return diff == 0;
}

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, s.find_last_not_of(" \t") - a + 1);
}

} // namespace
#endif

struct AgentBridge::Request {
    std::string method, path, body;
    std::map<std::string, std::string> headers;     // names in lower case

    std::string header(const char* name) const {
        const auto it = headers.find(name);
        return it == headers.end() ? std::string() : it->second;
    }
};

AgentBridge::~AgentBridge() {
    stop();
}

#ifdef __EMSCRIPTEN__

bool AgentBridge::start(int, const std::string&) { return false; }
void AgentBridge::stop() {}
void AgentBridge::publish_state(const std::string&, const uint8_t*, int, int) {}
void AgentBridge::poll_commands(const std::function<void(const std::string&, AgentReply&)>&) {}

#else

bool AgentBridge::start(int port, const std::string& bearer_token) {
    stop();
    net::init();
    token_ = bearer_token;
    const net::Socket s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s == net::kNone) return false;

    int on = 1;
#ifdef _WIN32
    // On Windows SO_REUSEADDR would let another program take over the port.
    ::setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof(on));
#else
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(static_cast<uint16_t>(port));
    socklen_t len = sizeof(addr);
    if (port < 0 || port > 65535 || !net::make_nonblocking(s) ||
        ::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(s, 16) != 0 ||
        ::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        net::close(s);
        return false;
    }
    bound_port_ = ntohs(addr.sin_port);
    listen_fd_ = static_cast<intptr_t>(s);
    running_.store(true);
    thread_ = std::thread([this]() { accept_loop(); });
    return true;
}

void AgentBridge::stop() {
    if (!running_.exchange(false)) return;
    // Callers may be waiting for a command or a picture that will not come any more.
    auto shutting_down = [](const std::shared_ptr<AgentCommand>& cmd) {
        {
            std::lock_guard<std::mutex> lk(cmd->mu);
            cmd->done = true;
            cmd->reply.status = 503;
            cmd->reply.json = "{\"error\":\"client shutting down\"}";
        }
        cmd->cv.notify_all();
    };
    {
        std::lock_guard<std::mutex> lk(cmd_mu_);
        for (; !cmd_queue_.empty(); cmd_queue_.pop()) shutting_down(cmd_queue_.front());
    }
    for (const auto& cmd : unfinished_) shutting_down(cmd);
    unfinished_.clear();
    {
        std::lock_guard<std::mutex> lk(state_mu_);
    }
    state_cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    net::close(static_cast<net::Socket>(listen_fd_));
    listen_fd_ = -1;
}

void AgentBridge::publish_state(const std::string& state_json,
                                const uint8_t* rgba, int width, int height) {
    {
        std::lock_guard<std::mutex> lk(state_mu_);
        latest_state_json_ = state_json;
        ++state_serial_;
        if (rgba && width > 0 && height > 0) {
            latest_rgba_.assign(rgba, rgba + static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
            latest_w_ = width;
            latest_h_ = height;
            ++frame_serial_;
        }
    }
    state_cv_.notify_all();
}

void AgentBridge::poll_commands(const std::function<void(const std::string&, AgentReply&)>& handler) {
    auto finish = [](const std::shared_ptr<AgentCommand>& cmd, AgentReply&& reply) {
        {
            std::lock_guard<std::mutex> lk(cmd->mu);
            cmd->reply = std::move(reply);
            cmd->done = true;
        }
        cmd->cv.notify_all();
    };
    auto abandoned = [](const std::shared_ptr<AgentCommand>& cmd) {
        std::lock_guard<std::mutex> lk(cmd->mu);
        return cmd->abandoned;
    };

    std::vector<std::shared_ptr<AgentCommand>> still;
    for (const auto& cmd : unfinished_) {
        if (abandoned(cmd)) continue;
        AgentReply reply = cmd->reply;          // only this thread changes it until it is done
        const auto more = reply.more;
        if (more(reply)) {
            reply.more = nullptr;
            finish(cmd, std::move(reply));
        } else {
            still.push_back(cmd);
        }
    }
    unfinished_ = std::move(still);

    std::queue<std::shared_ptr<AgentCommand>> fresh;
    {
        std::lock_guard<std::mutex> lk(cmd_mu_);
        std::swap(fresh, cmd_queue_);
    }
    for (; !fresh.empty(); fresh.pop()) {
        const auto& cmd = fresh.front();
        if (abandoned(cmd)) continue;
        AgentReply reply;
        handler(cmd->body_json, reply);
        if (reply.more) {
            cmd->reply = std::move(reply);
            unfinished_.push_back(cmd);
        } else {
            finish(cmd, std::move(reply));
        }
    }
}

void AgentBridge::accept_loop() {
    const auto listener = static_cast<net::Socket>(listen_fd_);
    auto forget_finished = [this](bool all) {
        for (auto it = callers_.begin(); it != callers_.end();) {
            if (all || it->done.load()) {
                it->thread.join();
                it = callers_.erase(it);
            } else {
                ++it;
            }
        }
    };
    while (running_.load()) {
        if (!net::wait(listener, true, false, 100).read) {
            forget_finished(false);
            continue;
        }
        const net::Socket s = ::accept(listener, nullptr, nullptr);
        if (s == net::kNone) continue;
        forget_finished(false);
        net::make_nonblocking(s);
        if (callers_.size() >= kMaxCallers) {
            send_json(static_cast<intptr_t>(s), 503, error_json("too many callers at once"));
            net::close(s);
            continue;
        }
        Caller& caller = callers_.emplace_back();
        caller.thread = std::thread([this, s, &caller]() {
            serve(static_cast<intptr_t>(s));
            net::finish(s, 1000);
            caller.done.store(true);
        });
    }
    forget_finished(true);
}

void AgentBridge::send_response(intptr_t fd, int status, const std::string& type,
                                const void* body, size_t len) const {
    std::string out = "HTTP/1.1 " + std::to_string(status) + " " + status_text(status) +
        "\r\nContent-Type: " + type +
        "\r\nContent-Length: " + std::to_string(len) +
        "\r\nCache-Control: no-store"
        "\r\nX-Content-Type-Options: nosniff"
        "\r\nCross-Origin-Resource-Policy: same-origin"
        "\r\nConnection: close\r\n\r\n";
    out.append(static_cast<const char*>(body), len);
    const auto s = static_cast<net::Socket>(fd);
    const auto deadline = Clock::now() + kAnswerTime;
    for (size_t sent = 0; sent < out.size();) {
        const int n = net::send_some(s, out.data() + sent, out.size() - sent);
        if (n < 0) return;                      // the caller hung up
        sent += static_cast<size_t>(n);
        if (n == 0) {
            if (!running_.load() || Clock::now() > deadline) return;
            net::wait(s, false, true, 100);
        }
    }
}

void AgentBridge::send_json(intptr_t fd, int status, const std::string& json) const {
    send_response(fd, status, "application/json; charset=utf-8", json.data(), json.size());
}

bool AgentBridge::read_request(intptr_t fd, Request& req, std::string& problem, int& status) const {
    const auto s = static_cast<net::Socket>(fd);
    const auto deadline = Clock::now() + kRequestTime;
    std::string raw;
    size_t head_end = std::string::npos;
    size_t body_len = 0;
    status = 400;
    problem = "bad request";
    char chunk[8192];
    while (head_end == std::string::npos || raw.size() < head_end + 4 + body_len) {
        const int n = net::receive_some(s, chunk, sizeof(chunk));
        if (n < 0) {
            status = 0;                         // hung up; nobody to answer
            return false;
        }
        if (n == 0) {
            if (!running_.load() || Clock::now() > deadline) {
                status = 408;
                problem = "the request did not arrive in time";
                return false;
            }
            net::wait(s, true, false, 100);
            continue;
        }
        raw.append(chunk, static_cast<size_t>(n));
        if (head_end != std::string::npos) continue;

        head_end = raw.find("\r\n\r\n");
        if (head_end == std::string::npos ? raw.size() > kMaxHeaderBytes : head_end > kMaxHeaderBytes) {
            status = 413;
            problem = "the request's headers are too long";
            return false;
        }
        if (head_end == std::string::npos) continue;

        const size_t line_end = raw.find("\r\n");
        const std::string line = raw.substr(0, line_end);
        const size_t sp1 = line.find(' ');
        const size_t sp2 = sp1 == std::string::npos ? sp1 : line.find(' ', sp1 + 1);
        if (sp2 == std::string::npos) return false;
        req.method = line.substr(0, sp1);
        req.path = line.substr(sp1 + 1, sp2 - sp1 - 1);
        req.path = req.path.substr(0, req.path.find('?'));
        for (size_t at = line_end; at < head_end;) {
            at += 2;
            const size_t end = std::min(raw.find("\r\n", at), head_end);
            const size_t colon = raw.find(':', at);
            if (colon == std::string::npos || colon >= end) return false;
            const std::string name = vchat::ascii_lower(raw.substr(at, colon - at));
            if (!req.headers.emplace(name, trimmed(raw.substr(colon + 1, end - colon - 1))).second &&
                (name == "host" || name == "content-length" || name == "authorization" || name == "origin")) {
                return false;                   // said twice, so nobody can know which one counts
            }
            at = end;
        }
        if (!req.header("transfer-encoding").empty()) {
            status = 411;
            problem = "send a Content-Length, not chunks";
            return false;
        }
        const std::string length = req.header("content-length");
        if (length.find_first_not_of("0123456789") != std::string::npos) return false;
        if (length.size() > 9 || (body_len = std::strtoul(length.c_str(), nullptr, 10)) > kMaxBodyBytes) {
            status = 413;
            problem = "the command is too long";
            return false;
        }
    }
    req.body = raw.substr(head_end + 4, body_len);
    return true;
}

bool AgentBridge::allowed(const Request& req, std::string& problem, int& status) const {
    status = 403;
    if (!is_this_computer(req.header("host"))) {
        problem = "use 127.0.0.1 or localhost as the host";
        return false;
    }
    const std::string origin = req.header("origin");
    const size_t scheme = origin.find("://");
    if (!origin.empty() && (scheme == std::string::npos || !is_this_computer(origin.substr(scheme + 3)))) {
        problem = "web pages may not use this port";
        return false;
    }
    if (req.header("sec-fetch-site") == "cross-site") {
        problem = "web pages may not use this port";
        return false;
    }
    if (!token_.empty()) {
        const std::string auth = req.header("authorization");
        const bool bearer = vchat::ascii_lower(auth.substr(0, 7)) == "bearer ";
        if (!bearer || !same_secret(trimmed(auth.substr(7)), token_)) {
            status = 401;
            problem = "unauthorized";
            return false;
        }
    }
    return true;
}

void AgentBridge::serve(intptr_t fd) {
    Request req;
    std::string problem;
    int status = 0;
    if (!read_request(fd, req, problem, status) || !allowed(req, problem, status)) {
        if (status) send_json(fd, status, error_json(problem));
        return;
    }

    // Looking waits for the next frame, so that a caller always sees what its last command did.
    if (req.path == "/health" || req.path == "/state") {
        if (req.method != "GET") return send_json(fd, 405, error_json("use GET"));
        std::string json;
        {
            std::unique_lock<std::mutex> lk(state_mu_);
            const uint64_t before = state_serial_;
            state_cv_.wait_for(lk, std::chrono::seconds(1),
                               [&]() { return state_serial_ > before || !running_.load(); });
            json = latest_state_json_;
        }
        return send_json(fd, 200, json);
    }

    if (req.path == "/frame.png") {
        if (req.method != "GET") return send_json(fd, 405, error_json("use GET"));
        std::vector<uint8_t> rgba;
        int w = 0, h = 0;
        {
            std::unique_lock<std::mutex> lk(state_mu_);
            const uint64_t before = frame_serial_;
            frame_waiters_.fetch_add(1);
            const bool fresh = state_cv_.wait_for(
                lk, std::chrono::seconds(5), [&]() { return frame_serial_ > before || !running_.load(); });
            frame_waiters_.fetch_sub(1);
            if (fresh && frame_serial_ > before) {
                rgba = latest_rgba_;
                w = latest_w_;
                h = latest_h_;
            }
        }
        if (rgba.empty()) return send_json(fd, 504, error_json("no frame was drawn"));
        const auto png = encode_rgba_png(rgba.data(), w, h);
        return send_response(fd, 200, "image/png", png.data(), png.size());
    }

    if (req.path == "/cmd") {
        if (req.method != "POST") return send_json(fd, 405, error_json("use POST"));
        const std::string type = vchat::ascii_lower(req.header("content-type"));
        if (!type.empty() && type.rfind("application/json", 0) != 0) {
            return send_json(fd, 415, error_json("send the command as Content-Type: application/json"));
        }
        auto cmd = std::make_shared<AgentCommand>();
        cmd->body_json = req.body;
        {
            std::lock_guard<std::mutex> lk(cmd_mu_);
            if (!running_.load()) return;
            cmd_queue_.push(cmd);
        }
        AgentReply reply;
        {
            std::unique_lock<std::mutex> lk(cmd->mu);
            if (cmd->cv.wait_for(lk, kCommandTime, [&]() { return cmd->done; })) {
                reply = cmd->reply;
            } else {
                cmd->abandoned = true;
                reply.status = 504;
                reply.json = error_json("the client did not get to the command in time");
            }
        }
        return send_json(fd, reply.status, reply.json);
    }

    send_json(fd, 404, error_json("not found"));
}

#endif // !__EMSCRIPTEN__

} // namespace openvchat
