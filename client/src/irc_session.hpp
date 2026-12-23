// OpenVChat SDL3 Client — V-Chat 2.0 IRC presence session (with optional TLS & UTF-8).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/avatar.hpp"
#include "vchat/chatproto.hpp"
#include "vchat/worldfolder.hpp"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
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
    bool ignored = false;                       // see set_ignored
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

// What the server has to say to everyone who connects. It belongs to the connection, not to a room.
struct MessageOfTheDay {
    enum class State { Waiting, Receiving, Complete, Missing };
    State state = State::Waiting;
    std::string heading, text, footer;          // without colours and the like
    unsigned lines = 0;
    bool truncated = false;                     // it was longer than anyone would read
};

// One V-Chat presence on an IRC server. A thread of its own does everything that waits (looking up
// the server, connecting, TLS, reading, and sending no faster than servers like), so every call here
// returns at once unless it says that it waits. In a browser there are no threads: call pump().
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
        // Accept exactly this certificate (SHA-256, hex) even if nobody vouches for it.
        std::string tls_pin;
        std::string password;
        std::string nick;                       // empty: a guest name
        std::string avatar = "Default.png";
        std::string worlds_root;
        std::string realname = "OpenVChat SDL3 Client";
        std::string channel;                    // joined once the server has welcomed us
        bool utf8_chat = true;                  // see text::WireLetters
        int code_page = 0;
        int timeout_ms = 15000;
    };

    enum class Phase { Offline, Connecting, Online };

    // Starts connecting. False, with a reason, if it cannot even begin. What comes of it shows in
    // phase(), last_error() and the events.
    bool start_connect(const ConnectParams& params, std::string* err_out = nullptr);
    // The same, but waits for the outcome.
    bool connect(const ConnectParams& params, std::string* err_out = nullptr);
    void disconnect(const std::string& quit_msg = "Leaving");

    // Asks for another channel ("#name" or "#name key"); the old one is left once the new one lets
    // us in. A "joined" or "refused" event follows. `spelled` is the same name as bytes, if it comes
    // from a file that has it in an old alphabet.
    bool start_join(const std::string& channel, std::string* err_out = nullptr, const std::string& spelled = {});
    // The same, but waits for the outcome.
    bool join(const std::string& channel, int timeout_ms = 10000, std::string* err_out = nullptr);
    void leave_channel();

    bool say(const std::string& text);
    bool whisper(const std::string& target_nick, const std::string& text);
    bool send_gesture(const std::string& gesture_name);
    bool send_action(const std::string& action_text);
    // The name changes when the server says so: a "renamed" or "refused" event follows.
    bool change_nick(const std::string& nick);
    static bool valid_nickname(const std::string& nick);
    // Hides what someone in this room says and does from now on, but not where they are. It follows them
    // when they change their name, and ends when they or we leave.
    bool set_ignored(const std::string& nick, bool ignored);
    // Asks for the message of the day anew.
    bool request_motd();
    void set_avatar(const std::string& avatar_file, const std::string& world_folder = "");

    // Updates our own place and broadcasts to the channel respecting V-Chat 2.0's
    // adaptive 1000..8000 ms rate limiter (or immediately if force=true).
    void update_place(const vchat::chatproto::Place& place, bool force = false);

    // Explicitly broadcast place now (e.g. after teleport/portal/join).
    void announce(const std::string& target = "");

    // Sends what is due. Only needed in a browser, once a frame; elsewhere the thread does it.
    void pump();

    // State inspection (thread-safe).
    Phase phase() const;
    bool is_connected() const { return phase() == Phase::Online; }
    bool is_joined() const;
    bool is_joining() const;
    std::string last_error() const;             // why the last connection failed or ended
    std::string last_refusal() const;           // why the last channel would not have us
    std::string untrusted_certificate() const;  // its SHA-256, when that is why connecting failed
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
    // Adds something of our own to the events: a kind ("notice", "refused", "error") and its text.
    void note(const std::string& kind, const std::string& words);

    // Called on the network thread when the channel's topic names a world.
    std::function<void(const std::string& world_name)> on_topic_world;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// "Guest" and four digits, for people who have not chosen a name yet.
std::string guest_nick();

} // namespace openvchat
