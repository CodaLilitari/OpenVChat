// OpenVChat SDL3 Client — Lane C loopback HTTP/JSON agent bridge.
// Allows OpenVChat's MCP server (vchat_* tools) to drive a running client and see its rendered view.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace openvchat {

// What a command answers. `more`, when set, is asked again every frame until it returns true: for
// things that take a while, such as connecting, so that the window never stops for them.
struct AgentReply {
    int status = 200;
    std::string json = "{\"ok\":true}";
    std::function<bool(AgentReply&)> more;
};

struct AgentCommand {
    std::string body_json;
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    bool abandoned = false;     // the caller stopped waiting
    AgentReply reply;
};

// GET /state and GET /frame.png look, POST /cmd acts. It listens on 127.0.0.1 only, but any web page
// the user has open can reach that too, so requests that come from other pages, or that name this
// computer by another name, are refused. A token keeps out other programs and users.
class AgentBridge {
public:
    AgentBridge() = default;
    ~AgentBridge();

    AgentBridge(const AgentBridge&) = delete;
    AgentBridge& operator=(const AgentBridge&) = delete;

    // Bind strictly on 127.0.0.1:<port> (port=0 picks an ephemeral port).
    bool start(int port, const std::string& bearer_token = "");
    void stop();
    int bound_port() const { return bound_port_; }
    bool running() const { return running_.load(); }

    // Called from the main thread each frame. The picture is only needed while someone waits for one.
    bool frame_wanted() const { return frame_waiters_.load() > 0; }
    void publish_state(const std::string& state_json,
                       const uint8_t* rgba, int width, int height);

    // Runs waiting POST /cmd requests on the main thread.
    void poll_commands(const std::function<void(const std::string& body_json, AgentReply& reply)>& handler);

private:
    struct Caller {
        std::thread thread;
        std::atomic<bool> done{false};
    };
    struct Request;

    void accept_loop();
    void serve(intptr_t fd);
    bool read_request(intptr_t fd, Request& req, std::string& problem, int& status) const;
    bool allowed(const Request& req, std::string& problem, int& status) const;
    void send_response(intptr_t fd, int status, const std::string& type, const void* body, size_t len) const;
    void send_json(intptr_t fd, int status, const std::string& json) const;

    intptr_t listen_fd_ = -1;
    int bound_port_ = 0;
    std::string token_;
    std::atomic<bool> running_{false};
    std::thread thread_;
    std::list<Caller> callers_;                 // used by the accepting thread only

    std::mutex state_mu_;
    std::condition_variable state_cv_;
    uint64_t state_serial_ = 0;
    uint64_t frame_serial_ = 0;
    std::atomic<int> frame_waiters_{0};
    std::string latest_state_json_ = "{}";
    std::vector<uint8_t> latest_rgba_;
    int latest_w_ = 0;
    int latest_h_ = 0;

    std::mutex cmd_mu_;
    std::queue<std::shared_ptr<AgentCommand>> cmd_queue_;
    std::vector<std::shared_ptr<AgentCommand>> unfinished_;     // main thread only
};

} // namespace openvchat
