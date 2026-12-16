// OpenVChat SDL3 Client — Lane C loopback HTTP/JSON agent bridge.
// Allows OpenVChat's MCP server (vchat_* tools) to drive a running client and see its rendered view.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace openvchat {

struct AgentCommand {
    std::string body_json;
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    int status_code = 200;
    std::string response_json;
};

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

    // Called from main thread each frame to keep latest state JSON and RGBA screenshot ready.
    void publish_state(const std::string& state_json,
                       const uint8_t* rgba, int width, int height);

    // Drain queued POST /cmd requests on the main thread.
    void poll_commands(const std::function<void(const std::string& body_json,
                                                int& status_code,
                                                std::string& response_json)>& handler);

    // Lightweight JSON string escaper + field extractor helpers.
    static std::string json_escape(const std::string& s);
    static std::string json_get_string(const std::string& json, const std::string& key);
    static bool json_get_double(const std::string& json, const std::string& key, double& out);
    static bool json_get_bool(const std::string& json, const std::string& key, bool& out);

private:
    void accept_loop();
    void handle_client(intptr_t client_fd);

    intptr_t listen_fd_ = -1;
    int bound_port_ = 0;
    std::string token_;
    std::atomic<bool> running_{false};
    std::thread thread_;

    mutable std::mutex state_mu_;
    std::string latest_state_json_ = "{}";
    std::vector<uint8_t> latest_rgba_;
    int latest_w_ = 0;
    int latest_h_ = 0;

    std::mutex cmd_mu_;
    std::queue<std::shared_ptr<AgentCommand>> cmd_queue_;
};

} // namespace openvchat
