// OpenVChat SDL3 Client — V-Chat 2.0 IRC presence session (with optional TLS & UTF-8).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/avatar.hpp"
#include "vchat/chatproto.hpp"
#include "vchat/worldfolder.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace openvchat {

struct RemoteMember {
    std::string nick;
    std::optional<vchat::chatproto::Place> place;
    std::string avatar_file;
    bool avatar_private = false;
    bool uses_vchat = false;
    std::string last_gesture;
    // Active gesture timeline animation state (steady clock start time)
    std::string active_gesture_name;
    std::chrono::steady_clock::time_point gesture_started{};
    bool gesture_active = false;
    // Local to this membership. A NICK change preserves it, leaving clears it.
    bool ignored = false;
};

struct ClientEvent {
    uint64_t seq = 0;
    std::string kind;   // said, whisper, whispered, gesture, action, arrived, appeared, left, renamed, joined, world, notice, refused, error, disconnected, portal
    std::string time_str;
    std::string who;
    std::string to;
    std::string text;
    std::string channel;
    std::string world;
    std::string gesture;
    double x = 0.0, y = 0.0, z = 0.0;
    bool has_pos = false;
};

// Belongs to the server connection, independent of the current room and chat history.
struct MessageOfTheDay {
    enum class State { Waiting, Receiving, Complete, Missing };
    State state = State::Waiting;
    std::string heading, text, footer;
    unsigned lines = 0;
    bool truncated = false;
};

class IrcSession {
public:
    IrcSession();
    ~IrcSession();

    IrcSession(const IrcSession&) = delete;
    IrcSession& operator=(const IrcSession&) = delete;

    struct ConnectParams {
        std::string server;
        int port = 6667;
        bool tls = false;
        std::string password;
        std::string nick = "Vespera";
        std::string avatar = "Default.png";
        std::string worlds_root;
        std::string realname = "OpenVChat SDL3 Client";
        bool utf8_chat = true;
        int timeout_ms = 15000;
    };

    // A private candidate keeps partial login state off the UI thread.
    // Discard cancelled candidates. The active session is never interrupted.
    std::unique_ptr<IrcSession> login_candidate() const;
    void cancel_login();
    bool connect(const ConnectParams& params, std::string* err_out = nullptr);
    void disconnect(const std::string& quit_msg = "Leaving");

    bool join(const std::string& channel, int timeout_ms = 10000, std::string* err_out = nullptr);
    void leave_channel();
    bool set_ignored(const std::string& nick, bool ignored);
    bool request_motd();
    static bool valid_nickname(const std::string& nick);
    bool request_nickname(const std::string& nick);

    bool say(const std::string& text);
    bool whisper(const std::string& target_nick, const std::string& text);
    bool send_gesture(const std::string& gesture_name);
    bool send_action(const std::string& action_text);
    void set_avatar(const std::string& avatar_file, const std::string& world_folder = "");

    // Updates our own place and broadcasts to the channel respecting V-Chat 2.0's
    // adaptive 1000..8000 ms rate limiter (or immediately if force=true).
    void update_place(const vchat::chatproto::Place& place, bool force = false);

    // Explicitly broadcast place now (e.g. after teleport/portal/join).
    void announce(const std::string& target = "");

    // State inspection (thread-safe).
    bool is_connected() const;
    bool is_joined() const;
    std::string nick() const;
    std::string server() const;
    int port() const;
    std::string channel() const;
    std::string topic_world_name() const;
    MessageOfTheDay message_of_the_day() const;
    std::string avatar_file() const;
    vchat::chatproto::Place my_place() const;
    std::vector<RemoteMember> members() const;
    std::vector<ClientEvent> events_since(uint64_t after_seq) const;
    uint64_t latest_event_seq() const;

    // Optional callback fired (on network thread or polled) when channel topic names a world.
    std::function<void(const std::string& world_name)> on_topic_world;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;

    bool send_raw_line(const std::vector<uint8_t>& line, bool pace = true);
    bool send_vchat(const std::string& target, const std::vector<uint8_t>& payload);
    void read_loop();
    void feed_incoming_bytes(const uint8_t* data, size_t len);
    void handle_line(const std::vector<uint8_t>& line);
    void handle_privmsg(const std::string& sender, const std::string& target,
                        const std::vector<uint8_t>& body, bool is_notice);
    uint16_t compute_avatar_extra(const std::string& avatar_file) const;
    void push_event(ClientEvent ev);
};

} // namespace openvchat
