// OpenVChat SDL3 Client — V-Chat 2.0 IRC presence session implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "irc_session.hpp"

#include "net_util.hpp"
#include "text.hpp"
#include "tls_stream.hpp"
#include "vchat/binary.hpp"
#include "vchat/letters.hpp"

#ifdef __EMSCRIPTEN__
#  include <emscripten/websocket.h>
#else
#  ifndef _WIN32
#    include <netinet/tcp.h>
#  endif
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <random>
#include <thread>
#include <unordered_map>

namespace openvchat {

namespace chatproto = vchat::chatproto;

namespace {

using Clock = std::chrono::steady_clock;

// Servers drop people who talk too fast. A few lines may go at once, then one now and then.
constexpr double kBurstLines = 6.0;
constexpr double kSecondsPerLine = 0.6;
constexpr size_t kMaxWaitingLines = 200;
constexpr size_t kMaxLineBytes = 510;           // and CR LF
constexpr size_t kMaxIncomingLine = 16 * 1024;
constexpr size_t kMaxMembers = 2000;
constexpr size_t kMaxNames = 4096;
constexpr int kNickTries = 8;
constexpr size_t kLongestNick = 60;             // bytes; servers decide, and most stop well before
constexpr unsigned kNoticeLines = 256;
constexpr size_t kNoticeBytes = 64 * 1024;
[[maybe_unused]] constexpr auto kQuietBeforePing = std::chrono::seconds(240);
[[maybe_unused]] constexpr auto kQuietBeforeGone = std::chrono::seconds(300);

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

bool same(const std::string& a, const std::string& b) {
    return vchat::ascii_lower(a) == vchat::ascii_lower(b);
}

bool is_channel(const std::string& name) {
    return !name.empty() && std::strchr("#&%+", name[0]) != nullptr;
}

bool ends_with_vwp(const std::string& file) {
    const std::string low = vchat::ascii_lower(file);
    return low.size() >= 4 && low.compare(low.size() - 4, 4, ".vwp") == 0;
}

int random_below(int n) {
    static std::mutex mu;
    static std::mt19937 rng{std::random_device{}()};
    std::lock_guard<std::mutex> lk(mu);
    return std::uniform_int_distribution<int>(0, n - 1)(rng);
}

std::string bytes_of(const std::vector<uint8_t>& v) {
    return std::string(v.begin(), v.end());
}

// The same without IRC's colours, bold and the like, for a view that shows plain text.
std::string without_styles(const std::string& line) {
    std::string out;
    const auto digits = [&](size_t& i) {
        for (int n = 0; n < 2 && i < line.size() && line[i] >= '0' && line[i] <= '9'; ++n) ++i;
    };
    for (size_t i = 0; i < line.size();) {
        const char c = line[i++];
        if (c == '\x03') {                      // a colour, or two: "4" or "4,12"
            digits(i);
            if (i + 1 < line.size() && line[i] == ',' && line[i + 1] >= '0' && line[i + 1] <= '9') digits(++i);
        } else if (c == '\t' || (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F)) {
            out.push_back(c);
        }
    }
    return out;
}

} // namespace

std::string guest_nick() {
    return "Guest" + std::to_string(1000 + random_below(9000));
}

struct IrcSession::Impl {
    explicit Impl(IrcSession& session) : owner(session) {}

    IrcSession& owner;

    // ---- What everyone may ask about, under mu.
    mutable std::mutex mu;
    std::condition_variable cv;
    ConnectParams params;
    Phase phase = Phase::Offline;
    std::string nick;
    std::string avatar = "Default.png";
    std::string world_folder;
    std::string channel;
    std::string wanted_channel;                 // asked for, not in yet
    std::string wanted_key;
    std::string topic_world;
    MessageOfTheDay motd;
    std::string last_error;
    std::string last_refusal;
    std::string untrusted;
    bool joined = false;
    int nick_tries = 0;
    bool old_cyrillic = false;                  // someone here writes Cyrillic as Windows did in 1998
    bool new_cyrillic = false;                  // someone here writes it in UTF-8
    // Names as the server spells them, by how we show them: servers know bytes, not letters.
    std::unordered_map<std::string, std::string> spelled;
    std::unordered_map<std::string, RemoteMember> members;
    std::deque<ClientEvent> events;
    uint64_t next_seq = 0;

    chatproto::Place me{0.0f, 0.0f, 0.0f, 64};
    // Adaptive V-Chat 2.0 place pacing (1000..8000 ms, PING every 5th broadcast).
    int place_interval_ms = 1000;
    int place_broadcasts = 0;
    bool has_sent_place = false;
    bool ping_in_flight = false;
    Clock::time_point last_place_sent{};
    Clock::time_point ping_sent_at{};

    // ---- What waits to be sent, under out_mu. Never take mu while holding it.
    struct Line {
        std::string bytes;
        std::string place_for;                  // a place message replaces an older one not sent yet
        bool chat = false;
    };
    std::mutex out_mu;
    std::deque<std::string> urgent;
    std::deque<Line> waiting;
    std::vector<std::string> newcomers;
    std::string goodbye;
    double allowance = kBurstLines;
    Clock::time_point allowance_at{};

    // ---- The connection, used by the network thread only.
    std::string tx;
    std::string rx;
    bool rx_skipping = false;
    Clock::time_point last_heard{};
    bool checked_on_server = false;
    std::atomic<bool> stop{false};
#ifdef __EMSCRIPTEN__
    EMSCRIPTEN_WEBSOCKET_T ws = 0;
    bool ws_open = false;
    Clock::time_point welcome_by{};
#else
    std::thread thread;
    net::Socket sock = net::kNone;
    std::unique_ptr<TlsStream> tls;
#endif

    // ---- Names and events -----------------------------------------------------------------------

    std::string shown(const std::string& bytes) {           // mu held
        const std::string out = text::from_wire(bytes, {params.code_page});
        if (std::any_of(bytes.begin(), bytes.end(), [](char c) { return (c & 0x80) != 0; })) {
            if (spelled.size() >= kMaxNames) spelled.clear();
            spelled[out] = bytes;
        }
        return out;
    }

    std::string as_spelled(const std::string& name) const { // mu held
        const auto it = spelled.find(name);
        if (it != spelled.end()) return it->second;
        return params.utf8_chat ? name : text::to_wire(name, {params.code_page, false});
    }

    // Chat is written the way most of the room can read it; see text::WireLetters.
    text::WireLetters wire_letters() const {                // mu held
        return {params.code_page, params.utf8_chat, old_cyrillic && !new_cyrillic};
    }

    std::string heard(const std::string& bytes) {           // mu held
        if (!chatproto::is_valid_utf8(bytes)) {
            old_cyrillic = old_cyrillic || (params.code_page == 0 && vchat::letters::looks_cyrillic(bytes) > 0);
        } else if (std::any_of(bytes.begin(), bytes.end(), [](char c) { return (c & 0xFC) == 0xD0; })) {
            new_cyrillic = true;                            // U+0400 to U+04FF
        }
        return text::from_wire(bytes, {params.code_page, true, old_cyrillic});
    }

    void event(ClientEvent ev) {
        std::lock_guard<std::mutex> lk(mu);
        // Here, so that what an ignored person says reaches neither the window nor a voice nor an agent.
        if (ev.kind == "said" || ev.kind == "whisper" || ev.kind == "notice" || ev.kind == "action" ||
            ev.kind == "gesture") {
            const auto it = members.find(vchat::ascii_lower(ev.who));
            if (it != members.end() && it->second.ignored) return;
        }
        ev.seq = ++next_seq;
        ev.time_str = now_hms();
        events.push_back(std::move(ev));
        while (events.size() > 500) events.pop_front();
        cv.notify_all();
    }

    void event(const char* kind, const std::string& who, const std::string& words = {}) {
        ClientEvent ev;
        ev.kind = kind;
        ev.who = who;
        ev.text = words;
        event(std::move(ev));
    }

    // ---- Sending --------------------------------------------------------------------------------

    // Every line goes through here, so none can smuggle in a second one.
    static bool acceptable(const std::string& line) {
        return !line.empty() && line.size() <= kMaxLineBytes &&
               line.find_first_of(std::string("\r\n\0", 3)) == std::string::npos;
    }

    bool send_now(const std::string& line) {
        if (!acceptable(line)) return false;
        std::lock_guard<std::mutex> lk(out_mu);
        urgent.push_back(line);
        return true;
    }

    bool send_in_turn(const std::string& line, bool chat = false, const std::string& place_for = {}) {
        if (!acceptable(line)) return false;
        std::lock_guard<std::mutex> lk(out_mu);
        if (!place_for.empty()) {
            for (auto& w : waiting) {
                if (w.place_for == place_for) {
                    w.bytes = line;
                    return true;
                }
            }
        }
        if (waiting.size() >= kMaxWaitingLines) return false;
        waiting.push_back(Line{line, place_for, chat});
        return true;
    }

    bool send_vchat(const std::string& target, const std::vector<uint8_t>& payload, bool is_place) {
        return send_in_turn("PRIVMSG " + target + " :" + bytes_of(chatproto::ctcp(chatproto::kCtcpTag, payload)),
                            false, is_place ? target : std::string());
    }

    // The bytes left for words in one message, once the server has put our whole name in front.
    static size_t room_for_words(const std::string& my_nick, const std::string& target) {
        const size_t name = my_nick.size() + 77;            // ":" nick "!" 10 "@" 63 " "
        const size_t frame = 10 + target.size();            // "PRIVMSG " target " :"
        return name + frame + 100 < kMaxLineBytes ? kMaxLineBytes - name - frame : 100;
    }

    uint16_t avatar_extra(const std::string& file) const {
        if (!ends_with_vwp(file)) return 0;
        std::string root, world;
        {
            std::lock_guard<std::mutex> lk(mu);
            root = params.worlds_root;
            world = world_folder;
        }
        try {
            const auto found = vchat::worldfolder::find_avatar_file(root, world, file);
            return chatproto::avatar_extra(file, vchat::read_file_bytes(found ? *found : file));
        } catch (const vchat::FormatError&) {
            return 0;
        }
    }

    void announce(const std::string& to) {                  // to: a name as spelled, or empty for the channel
        std::string target, file, my_nick, my_channel;
        chatproto::Place place;
        int code_page = 0;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!joined) return;
            my_channel = as_spelled(channel);
            my_nick = as_spelled(nick);
            target = to.empty() ? my_channel : to;
            code_page = params.code_page;
            file = avatar;
            place = me;
        }
        if (!file.empty()) {
            chatproto::AvatarNote note;
            note.file = code_page ? text::to_wire(file, {code_page}) : vchat::letters::write(file);
            note.extra = avatar_extra(file);
            note.is_private = ends_with_vwp(file);
            send_vchat(target, chatproto::encode_avatar(note, my_nick, my_channel), false);
        }
        send_vchat(target, chatproto::encode_place(place), true);
    }

    // Moves what may go now into tx, and says how long until more may.
    int fill_tx() {
        for (;;) {
            std::vector<std::string> greet;
            {
                std::lock_guard<std::mutex> lk(out_mu);
                for (; !urgent.empty(); urgent.pop_front()) tx += urgent.front() + "\r\n";
                const auto now = Clock::now();
                allowance = std::min(kBurstLines, allowance +
                    std::chrono::duration<double>(now - allowance_at).count() / kSecondsPerLine);
                allowance_at = now;
                for (; !waiting.empty() && allowance >= 1.0; waiting.pop_front(), allowance -= 1.0) {
                    tx += waiting.front().bytes + "\r\n";
                }
                if (!waiting.empty()) return static_cast<int>((1.0 - allowance) * kSecondsPerLine * 1000.0) + 1;
                greet.swap(newcomers);
            }
            if (greet.empty()) return 1000;
            // V-Chat tells each newcomer who and where we are. When many come at once, tell the channel.
            if (greet.size() > 2) {
                announce("");
            } else {
                for (const auto& who : greet) announce(who);
            }
        }
    }

    // ---- Receiving ------------------------------------------------------------------------------

    void handle_bytes(const char* data, size_t len) {
        last_heard = Clock::now();
        checked_on_server = false;
        rx.append(data, len);
        size_t start = 0;
        for (size_t end; (end = rx.find('\n', start)) != std::string::npos; start = end + 1) {
            size_t stop_at = end;
            while (stop_at > start && rx[stop_at - 1] == '\r') --stop_at;
            if (!rx_skipping && stop_at > start) handle_line(rx.substr(start, stop_at - start));
            rx_skipping = false;
        }
        rx.erase(0, start);
        if (rx.size() > kMaxIncomingLine) {                 // no server sends such a line; pass over it
            rx.clear();
            rx_skipping = true;
        }
    }

    void handle_line(const std::string& line);
    void handle_message(const std::string& sender_bytes, const std::string& target_bytes,
                        const std::string& body, bool is_notice);
    void we_joined(const std::string& channel_bytes);

    void greet_server() {
        std::string pass, my_nick, real;
        {
            std::lock_guard<std::mutex> lk(mu);
            pass = params.password;
            my_nick = as_spelled(nick);
            real = params.realname;
        }
        if (!pass.empty()) {
            send_now((pass.find(' ') != std::string::npos || pass[0] == ':' ? "PASS :" : "PASS ") + pass);
        }
        send_now("NICK " + my_nick);
        std::string user;
        for (const char c : my_nick) {
            if (std::isalnum(static_cast<unsigned char>(c)) && user.size() < 9) user.push_back(c);
        }
        send_now("USER " + (user.empty() ? "vchat" : user) + " 0 * :" + real);
    }

    void ask_to_join(const std::string& name, const std::string& key) {
        std::string line;
        {
            std::lock_guard<std::mutex> lk(mu);
            line = "JOIN " + as_spelled(name) + (key.empty() ? "" : " " + key);
        }
        send_now(line);
    }

    // The connection is over, for the reason given, or because we wanted it ("").
    void ended(const std::string& why) {
        size_t unsent = 0;
        {
            std::lock_guard<std::mutex> lk(out_mu);
            for (const auto& w : waiting) unsent += w.chat ? 1u : 0u;
            waiting.clear();
            urgent.clear();
            newcomers.clear();
        }
        bool was_online = false;
        {
            std::lock_guard<std::mutex> lk(mu);
            was_online = phase == Phase::Online;
            phase = Phase::Offline;
            joined = false;
            wanted_channel.clear();
            members.clear();
            motd = {};
            if (!why.empty()) last_error = why;
        }
        if (!why.empty()) {
            std::string words = why;
            if (unsent) words += "; the last " + std::to_string(unsent) + " lines were not sent";
            event(was_online ? "disconnected" : "error", "", words);
        }
        cv.notify_all();
    }

#ifndef __EMSCRIPTEN__
    // ---- The network thread ---------------------------------------------------------------------

    bool open_connection(std::string& why) {
        std::string server, pin;
        int port = 0;
        bool use_tls = false;
        Clock::time_point deadline;
        {
            std::lock_guard<std::mutex> lk(mu);
            server = params.server;
            port = params.port;
            use_tls = params.tls;
            pin = params.tls_pin;
            deadline = Clock::now() + std::chrono::milliseconds(params.timeout_ms);
        }

        // Looking up a name cannot be interrupted, so it gets a thread that nobody has to wait for.
        struct Lookup {
            std::mutex mu;
            std::condition_variable cv;
            bool done = false;
            addrinfo* found = nullptr;
            ~Lookup() { if (found) freeaddrinfo(found); }
        };
        auto lookup = std::make_shared<Lookup>();
        std::thread([lookup, server, port]() {
            addrinfo hints{};
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* found = nullptr;
            const int rc = getaddrinfo(server.c_str(), std::to_string(port).c_str(), &hints, &found);
            std::lock_guard<std::mutex> lk(lookup->mu);
            lookup->found = rc == 0 ? found : nullptr;
            lookup->done = true;
            lookup->cv.notify_all();
        }).detach();
        {
            std::unique_lock<std::mutex> lk(lookup->mu);
            while (!lookup->done && !stop.load() && Clock::now() < deadline) {
                lookup->cv.wait_for(lk, std::chrono::milliseconds(50));
            }
            if (stop.load()) return false;
            if (!lookup->found) {
                why = lookup->done ? "there is no server called " + server + ", or no network"
                                   : "looking up " + server + " took too long";
                return false;
            }
        }

        for (const addrinfo* a = lookup->found; a && sock == net::kNone && !stop.load(); a = a->ai_next) {
            const net::Socket s = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (s == net::kNone) continue;
            net::make_nonblocking(s);
            bool ok = ::connect(s, a->ai_addr, static_cast<socklen_t>(a->ai_addrlen)) == 0;
            if (!ok && net::would_block()) {
                const auto give_up = std::min(deadline, Clock::now() + std::chrono::seconds(a->ai_next ? 5 : 60));
                while (!ok && !stop.load() && Clock::now() < give_up) {
                    if (!net::wait(s, false, true, 50).write) continue;
                    int error = 0;
                    socklen_t len = sizeof(error);
                    ::getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &len);
                    ok = error == 0;
                    break;
                }
            }
            if (ok) sock = s;
            else net::close(s);
        }
        if (stop.load()) return false;
        if (sock == net::kNone) {
            why = server + " does not answer on port " + std::to_string(port);
            return false;
        }
        const int on = 1;
        ::setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));

        if (use_tls) {
            tls = std::make_unique<TlsStream>();
            std::string fingerprint;
            const bool ok = tls->start(sock, server, pin, [&]() { return stop.load() || Clock::now() > deadline; },
                                       why, fingerprint);
            std::lock_guard<std::mutex> lk(mu);
            untrusted = ok ? std::string() : fingerprint;
            return ok;
        }
        return true;
    }

    int stream_send(const char* data, size_t len) {
        return tls ? tls->write(data, len) : net::send_some(sock, data, len);
    }

    int stream_receive(char* data, size_t len) {
        return tls ? tls->read(data, len) : net::receive_some(sock, data, len);
    }

    bool flush_tx() {
        while (!tx.empty()) {
            const int n = stream_send(tx.data(), tx.size());
            if (n < 0) return false;
            if (n == 0) break;
            tx.erase(0, static_cast<size_t>(n));
        }
        return true;
    }

    void say_goodbye() {
        {
            std::lock_guard<std::mutex> lk(out_mu);
            for (; !urgent.empty(); urgent.pop_front()) tx += urgent.front() + "\r\n";
            int chat_lines = 0;                             // the last words still go out
            for (; !waiting.empty() && chat_lines < 4; waiting.pop_front()) {
                if (!waiting.front().chat) continue;
                tx += waiting.front().bytes + "\r\n";
                ++chat_lines;
            }
            waiting.clear();
            tx += "QUIT :" + goodbye + "\r\n";
        }
        const auto deadline = Clock::now() + std::chrono::milliseconds(500);
        while (flush_tx() && !tx.empty() && Clock::now() < deadline) net::wait(sock, false, true, 20);
    }

    void run() {
        std::string why;
        if (open_connection(why)) {
            greet_server();
            Clock::time_point welcome_by;
            {
                std::lock_guard<std::mutex> lk(mu);
                welcome_by = Clock::now() + std::chrono::milliseconds(params.timeout_ms);
            }
            last_heard = Clock::now();
            std::vector<char> chunk(16 * 1024);
            while (!stop.load()) {
                const int due_ms = fill_tx();
                const bool can_send = flush_tx();
                int got = 1;                                // read even then: it may say why it closed
                for (int i = 0; i < 16 && got > 0; ++i) {
                    got = stream_receive(chunk.data(), chunk.size());
                    if (got > 0) handle_bytes(chunk.data(), static_cast<size_t>(got));
                }
                if (got < 0 || (got == 0 && !can_send)) {
                    std::lock_guard<std::mutex> lk(mu);
                    why = last_error.empty() ? params.server + " closed the connection" : last_error;
                    break;
                }
                const auto now = Clock::now();
                {
                    std::lock_guard<std::mutex> lk(mu);
                    if (phase == Phase::Connecting && (now > welcome_by || nick_tries > kNickTries)) {
                        why = last_error.empty() ? params.server + " did not welcome us in time" : last_error;
                        break;
                    }
                }
                if (now - last_heard > kQuietBeforeGone) {
                    why = "the server stopped answering";
                    break;
                }
                if (now - last_heard > kQuietBeforePing && !checked_on_server) {
                    checked_on_server = true;
                    send_now("PING :openvchat");
                }
                if (got == 0) {
                    const bool stuck = !tx.empty();
                    net::wait(sock, true, stuck && !(tls && tls->write_waits_for_read()),
                              std::clamp(due_ms, 1, 20));
                }
            }
            if (stop.load()) say_goodbye();
        }
        if (tls) tls->finish();
        tls.reset();
        net::finish(sock, 200);
        sock = net::kNone;
        ended(stop.load() ? std::string() : why);
    }
#endif // !__EMSCRIPTEN__
};

IrcSession::IrcSession() : impl_(std::make_unique<Impl>(*this)) {
#ifndef __EMSCRIPTEN__
    net::init();
#endif
}

IrcSession::~IrcSession() {
    disconnect();
}

bool IrcSession::start_connect(const ConnectParams& params_in, std::string* err_out) {
    disconnect();

    ConnectParams params = params_in;
    if (params.nick.empty()) params.nick = guest_nick();
    params.realname = text::one_line(params.realname);
    std::string problem;
    if (!text::is_irc_word(params.server)) {
        problem = params.server.empty() ? "no server given" : "that is not a server's name";
    } else if (params.port < 1 || params.port > 65535) {
        problem = "a port is a number from 1 to 65535";
    } else if (!valid_nickname(params.nick)) {
        problem = "a nickname cannot have spaces, commas or line breaks in it";
    } else if (text::one_line(params.password) != params.password) {
        problem = "the password has a line break in it";
#ifndef __EMSCRIPTEN__
    } else if (params.tls && !TlsStream::available()) {
        problem = "this build of OpenVChat has no TLS";
#endif
    }
    if (!problem.empty()) {
        if (err_out) *err_out = problem;
        impl_->event("error", "", problem);
        return false;
    }

    Impl& d = *impl_;
    {
        std::lock_guard<std::mutex> lk(d.mu);
        d.params = params;
        d.phase = Phase::Connecting;
        d.nick = params.nick;
        d.nick_tries = 0;
        d.avatar = params.avatar;
        d.channel.clear();
        d.wanted_channel.clear();
        d.wanted_key.clear();
        d.topic_world.clear();
        d.motd = {};
        d.last_error.clear();
        d.last_refusal.clear();
        d.untrusted.clear();
        d.joined = false;
        d.old_cyrillic = false;
        d.new_cyrillic = false;
        d.members.clear();
        d.spelled.clear();
        d.place_interval_ms = 1000;
        d.place_broadcasts = 0;
        d.has_sent_place = false;
        d.ping_in_flight = false;
    }
    {
        std::lock_guard<std::mutex> lk(d.out_mu);
        d.urgent.clear();
        d.waiting.clear();
        d.newcomers.clear();
        d.allowance = kBurstLines;
        d.allowance_at = Clock::now();
    }
    d.tx.clear();
    d.rx.clear();
    d.rx_skipping = false;
    d.stop.store(false);
    if (!params.channel.empty() && !start_join(params.channel, &problem)) d.event("refused", "", problem);

#ifdef __EMSCRIPTEN__
    std::string url = params.server;
    if (url.rfind("ws://", 0) != 0 && url.rfind("wss://", 0) != 0) {
        url = std::string(params.tls ? "wss://" : "ws://") + params.server + ":" + std::to_string(params.port);
    }
    EmscriptenWebSocketCreateAttributes attr;
    emscripten_websocket_init_create_attributes(&attr);
    attr.url = url.c_str();
    attr.protocols = "binary";
    attr.createOnMainThread = EM_TRUE;
    d.ws = emscripten_websocket_is_supported() ? emscripten_websocket_new(&attr) : 0;
    if (d.ws <= 0) {
        d.ws = 0;
        problem = "could not open a WebSocket to " + url;
        d.ended(problem);
        if (err_out) *err_out = problem;
        return false;
    }
    d.ws_open = false;
    d.welcome_by = Clock::now() + std::chrono::milliseconds(params.timeout_ms);
    emscripten_websocket_set_onopen_callback(
        d.ws, &d, [](int, const EmscriptenWebSocketOpenEvent* ev, void* ud) -> EM_BOOL {
            auto* self = static_cast<Impl*>(ud);
            if (ev->socket != self->ws) return EM_TRUE;
            self->ws_open = true;
            self->greet_server();
            return EM_TRUE;
        });
    emscripten_websocket_set_onmessage_callback(
        d.ws, &d, [](int, const EmscriptenWebSocketMessageEvent* ev, void* ud) -> EM_BOOL {
            auto* self = static_cast<Impl*>(ud);
            if (ev->socket != self->ws || !ev->data) return EM_TRUE;
            const size_t len = ev->isText && ev->numBytes > 0 ? ev->numBytes - 1 : ev->numBytes;
            self->handle_bytes(reinterpret_cast<const char*>(ev->data), len);
            return EM_TRUE;
        });
    emscripten_websocket_set_onclose_callback(
        d.ws, &d, [](int, const EmscriptenWebSocketCloseEvent* ev, void* ud) -> EM_BOOL {
            auto* self = static_cast<Impl*>(ud);
            if (ev->socket != self->ws) return EM_TRUE;
            emscripten_websocket_delete(self->ws);
            self->ws = 0;
            self->ws_open = false;
            self->ended(self->last_error.empty() ? "the connection closed" : self->last_error);
            return EM_TRUE;
        });
#else
    d.thread = std::thread([&d]() { d.run(); });
#endif
    return true;
}

bool IrcSession::connect(const ConnectParams& params, std::string* err_out) {
    if (!start_connect(params, err_out)) return false;
#ifndef __EMSCRIPTEN__
    std::unique_lock<std::mutex> lk(impl_->mu);
    impl_->cv.wait(lk, [&]() { return impl_->phase != Phase::Connecting; });
    if (impl_->phase == Phase::Online) return true;
    if (err_out) *err_out = impl_->last_error;
    return false;
#else
    return true;
#endif
}

void IrcSession::disconnect(const std::string& quit_msg) {
    Impl& d = *impl_;
    {
        std::lock_guard<std::mutex> lk(d.out_mu);
        d.goodbye = text::cut(text::one_line(quit_msg), 200);
    }
    d.stop.store(true);
#ifdef __EMSCRIPTEN__
    if (d.ws) {
        const EMSCRIPTEN_WEBSOCKET_T ws = d.ws;
        if (d.ws_open) {
            d.tx += "QUIT :" + d.goodbye + "\r\n";
            emscripten_websocket_send_binary(ws, d.tx.data(), static_cast<uint32_t>(d.tx.size()));
            d.tx.clear();
        }
        d.ws = 0;                                           // its callbacks no longer mean anything to us
        d.ws_open = false;
        emscripten_websocket_close(ws, 1000, "Leaving");
        emscripten_websocket_delete(ws);
        d.ended("");
    }
#else
    if (d.thread.joinable()) d.thread.join();
#endif
}

void IrcSession::pump() {
#ifdef __EMSCRIPTEN__
    Impl& d = *impl_;
    if (!d.ws) return;
    if (d.phase == Phase::Connecting && Clock::now() > d.welcome_by) {
        const std::string why = d.params.server + " did not welcome us in time";
        disconnect();
        d.last_error = why;
        d.event("error", "", why);
        return;
    }
    if (!d.ws_open) return;
    (void)d.fill_tx();
    if (!d.tx.empty()) {
        emscripten_websocket_send_binary(d.ws, d.tx.data(), static_cast<uint32_t>(d.tx.size()));
        d.tx.clear();
    }
#endif
}

bool IrcSession::start_join(const std::string& channel_in, std::string* err_out, const std::string& spelled) {
    std::string name = channel_in, key;
    const size_t space = name.find(' ');
    if (space != std::string::npos) {
        key = name.substr(space + 1);
        name.resize(space);
    }
    if (!name.empty() && !is_channel(name)) name = "#" + name;
    if (!text::is_irc_word(name) || name.size() < 2 || (!key.empty() && !text::is_irc_word(key))) {
        if (err_out) *err_out = "that is not a channel's name";
        return false;
    }
    bool online = false;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->phase == Phase::Offline) {
            if (err_out) *err_out = "not connected";
            return false;
        }
        impl_->last_refusal.clear();
        if (impl_->joined && same(impl_->channel, name)) {  // there already; the server would not answer
            impl_->wanted_channel.clear();
            return true;
        }
        if (!spelled.empty() && spelled != name && text::is_irc_word(spelled)) impl_->spelled[name] = spelled;
        impl_->wanted_channel = name;
        impl_->wanted_key = key;
        online = impl_->phase == Phase::Online;
    }
    if (online) impl_->ask_to_join(name, key);              // otherwise the welcome does it
    return true;
}

bool IrcSession::join(const std::string& channel, int timeout_ms, std::string* err_out) {
    if (!start_join(channel, err_out)) return false;
#ifndef __EMSCRIPTEN__
    std::unique_lock<std::mutex> lk(impl_->mu);
    impl_->cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&]() { return impl_->wanted_channel.empty(); });
    if (!impl_->wanted_channel.empty() || !impl_->last_refusal.empty() || !impl_->joined) {
        if (err_out) {
            *err_out = "could not join " + channel +
                       (impl_->last_refusal.empty() ? std::string() : ": " + impl_->last_refusal);
        }
        impl_->wanted_channel.clear();
        return false;
    }
#else
    (void)timeout_ms;
#endif
    return true;
}

void IrcSession::leave_channel() {
    std::string line;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (!impl_->joined) return;
        line = "PART " + impl_->as_spelled(impl_->channel);
        impl_->joined = false;
        impl_->members.clear();
        impl_->topic_world.clear();
    }
    impl_->send_now(line);
}

bool IrcSession::say(const std::string& words_in) {
    std::string target, my_nick, my_channel;
    text::WireLetters letters;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (!impl_->joined) return false;
        target = impl_->as_spelled(impl_->channel);
        my_nick = impl_->nick;
        my_channel = impl_->channel;
        letters = impl_->wire_letters();
    }
    const std::string words = text::one_line(text::valid_utf8(words_in));
    const auto pieces = text::split_for_wire(words, letters, Impl::room_for_words(my_nick, target));
    if (pieces.empty()) return false;
    for (const auto& piece : pieces) {
        if (!impl_->send_in_turn("PRIVMSG " + target + " :" + piece, true)) return false;
    }
    ClientEvent ev;
    ev.kind = "said";
    ev.who = my_nick;
    ev.channel = my_channel;
    ev.text = words;
    impl_->event(std::move(ev));
    return true;
}

bool IrcSession::whisper(const std::string& target_nick, const std::string& words_in) {
    if (!text::is_irc_word(target_nick) || is_channel(target_nick)) return false;
    std::string target, my_nick;
    text::WireLetters letters;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->phase != Phase::Online) return false;
        target = impl_->as_spelled(target_nick);
        my_nick = impl_->nick;
        letters = impl_->wire_letters();
    }
    const std::string words = text::one_line(text::valid_utf8(words_in));
    const auto pieces = text::split_for_wire(words, letters, Impl::room_for_words(my_nick, target));
    if (pieces.empty()) return false;
    for (const auto& piece : pieces) {
        if (!impl_->send_in_turn("PRIVMSG " + target + " :" + piece, true)) return false;
    }
    ClientEvent ev;
    ev.kind = "whispered";
    ev.who = my_nick;
    ev.to = target_nick;
    ev.text = words;
    impl_->event(std::move(ev));
    return true;
}

bool IrcSession::send_gesture(const std::string& gesture_name) {
    const auto action = chatproto::gesture_action(gesture_name);
    if (!action) return false;
    std::string target, my_nick;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (!impl_->joined) return false;
        target = impl_->as_spelled(impl_->channel);
        my_nick = impl_->nick;
    }
    if (!impl_->send_in_turn("PRIVMSG " + target + " :\x01" "ACTION " + *action + "\x01", true)) return false;
    ClientEvent ev;
    ev.kind = "gesture";
    ev.who = my_nick;
    ev.gesture = *action;
    impl_->event(std::move(ev));
    return true;
}

bool IrcSession::send_action(const std::string& action_text) {
    std::string target, my_nick;
    text::WireLetters letters;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (!impl_->joined) return false;
        target = impl_->as_spelled(impl_->channel);
        my_nick = impl_->nick;
        letters = impl_->wire_letters();
    }
    const std::string words = text::one_line(text::valid_utf8(action_text));
    const auto pieces = text::split_for_wire(words, letters, Impl::room_for_words(my_nick, target) - 9);
    if (pieces.empty()) return false;
    for (const auto& piece : pieces) {
        if (!impl_->send_in_turn("PRIVMSG " + target + " :\x01" "ACTION " + piece + "\x01", true)) return false;
    }
    impl_->event("action", my_nick, words);
    return true;
}

bool IrcSession::valid_nickname(const std::string& nick) {
    return text::is_irc_word(nick) && !is_channel(nick) && nick.size() <= kLongestNick;
}

bool IrcSession::set_ignored(const std::string& nick, bool ignored) {
    std::lock_guard<std::mutex> lk(impl_->mu);
    const auto it = impl_->members.find(vchat::ascii_lower(nick));
    if (!impl_->joined || it == impl_->members.end()) return false;
    it->second.ignored = ignored;
    if (ignored) it->second.gesture_active = false;
    return true;
}

bool IrcSession::request_motd() {
    return is_connected() && impl_->send_in_turn("MOTD");
}

bool IrcSession::change_nick(const std::string& nick) {
    if (!valid_nickname(nick)) return false;
    std::string line;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        if (impl_->phase != Phase::Online) return false;
        line = "NICK " + impl_->as_spelled(nick);
    }
    return impl_->send_now(line);
}

void IrcSession::set_avatar(const std::string& avatar_file, const std::string& world_folder) {
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        impl_->avatar = avatar_file;
        if (!world_folder.empty()) impl_->world_folder = world_folder;
    }
    announce();
}

void IrcSession::announce(const std::string& target) {
    std::string spelled;
    if (!target.empty()) {
        std::lock_guard<std::mutex> lk(impl_->mu);
        spelled = impl_->as_spelled(target);
    }
    impl_->announce(spelled);
}

void IrcSession::update_place(const chatproto::Place& place, bool force) {
    std::string target, server;
    bool send_ping = false;
    const auto now = Clock::now();
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        Impl& d = *impl_;
        const bool moved = std::fabs(place.x - d.me.x) > 0.02f || std::fabs(place.y - d.me.y) > 0.02f ||
                           std::fabs(place.z - d.me.z) > 0.02f || place.heading != d.me.heading;
        if (!d.joined) {
            d.me = place;
            return;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - d.last_place_sent).count();
        // A place too small or too soon to tell waits: d.me stays what the others were last told.
        if (!force && !(moved && (!d.has_sent_place || elapsed >= d.place_interval_ms))) return;
        d.me = place;
        d.last_place_sent = now;
        d.has_sent_place = true;
        d.place_broadcasts++;
        target = d.as_spelled(d.channel);
        server = d.params.server;
        if ((d.place_broadcasts % 5 == 0 || d.place_interval_ms >= 8000) && !d.ping_in_flight) {
            send_ping = true;
            d.ping_in_flight = true;
            d.ping_sent_at = now;
        }
    }
    impl_->send_vchat(target, chatproto::encode_place(place), true);
    if (send_ping) impl_->send_now("PING " + server);
}

void IrcSession::Impl::we_joined(const std::string& channel_bytes) {
    std::string old_channel, now_in;
    {
        std::lock_guard<std::mutex> lk(mu);
        now_in = shown(channel_bytes);
        if (joined && !same(channel, now_in)) old_channel = as_spelled(channel);
        if (!same(channel, now_in)) old_cyrillic = new_cyrillic = false;
        channel = now_in;
        joined = true;
        members.clear();                                    // the server names everyone next
        topic_world.clear();
        has_sent_place = false;
        if (same(wanted_channel, now_in)) wanted_channel.clear();
    }
    if (!old_channel.empty()) send_now("PART " + old_channel);
    announce("");
    ClientEvent ev;
    ev.kind = "joined";
    ev.channel = now_in;
    event(std::move(ev));
}

void IrcSession::Impl::handle_line(const std::string& line) {
    size_t pos = 0;
    std::string sender;                                     // as spelled on the wire
    if (line[0] == ':') {
        const size_t space = std::min(line.find(' '), line.size());
        const std::string prefix = line.substr(1, space - 1);
        sender = prefix.substr(0, prefix.find('!'));
        pos = space;
    }
    std::vector<std::string> args;
    while (args.size() < 32) {
        pos = line.find_first_not_of(' ', pos);
        if (pos == std::string::npos) break;
        if (line[pos] == ':' && !args.empty()) {
            args.push_back(line.substr(pos + 1));
            break;
        }
        const size_t end = std::min(line.find(' ', pos), line.size());
        args.push_back(line.substr(pos, end - pos));
        pos = end;
    }
    if (args.empty()) return;
    std::string cmd = args[0];
    for (char& c : cmd) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    const std::string last = args.size() > 1 ? args.back() : std::string();

    // Is this line about us, and about the channel we are in?
    auto is_me = [&](const std::string& bytes) { return same(shown(bytes), nick); };              // mu held
    auto is_here = [&](const std::string& bytes) { return joined && same(shown(bytes), channel); }; // mu held

    bool online = false;
    {
        std::lock_guard<std::mutex> lk(mu);
        online = phase == Phase::Online;
    }

    if (cmd == "PING") {
        send_now("PONG :" + last.substr(0, 400));
    } else if (cmd == "PONG") {
        // V-Chat 2.0 adaptive place interval update (0x004188ff).
        std::lock_guard<std::mutex> lk(mu);
        if (ping_in_flight) {
            ping_in_flight = false;
            const int rtt = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
                Clock::now() - ping_sent_at).count());
            const int next = rtt < place_interval_ms ? rtt : (place_interval_ms + rtt) / 2;
            place_interval_ms = std::clamp(next, 1000, 8000);
        }
    } else if (cmd == "001") {
        std::string join_now, key;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (args.size() > 1) nick = shown(args[1]);
            phase = Phase::Online;
            last_error.clear();
            join_now = wanted_channel;
            key = wanted_key;
            cv.notify_all();
        }
        if (!join_now.empty()) ask_to_join(join_now, key);
    } else if (cmd == "433" || cmd == "432" || cmd == "436" || (cmd == "437" && !online)) {
        if (online) return event("refused", "", text::from_wire(last));
        std::string try_next;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (++nick_tries > kNickTries) {
                last_error = "the server accepts none of the nicknames tried; choose another one";
                return;                                     // it will not welcome us, and this is why
            }
            if (cmd == "432") {
                nick = guest_nick();                        // not a name this server allows at all
            } else if (nick_tries < 3) {
                nick += "_";
            } else {                                        // short, as some servers cut names at nine letters
                nick = text::cut(params.nick, 5) + std::to_string(100 + random_below(900));
            }
            try_next = as_spelled(nick);
        }
        send_now("NICK " + try_next);
    } else if (cmd == "375" || cmd == "372" || cmd == "376" || cmd == "422") {
        // Heading, line, end, or that there is none. What was there stays until the server starts anew.
        const std::string words = args.size() > 2 ? without_styles(text::from_wire(last)) : std::string();
        std::lock_guard<std::mutex> lk(mu);
        if (cmd == "375" || cmd == "422" || motd.state != MessageOfTheDay::State::Receiving) motd = {};
        motd.state = cmd == "376" ? MessageOfTheDay::State::Complete
                   : cmd == "422" ? MessageOfTheDay::State::Missing : MessageOfTheDay::State::Receiving;
        if (cmd != "372") {
            (cmd == "375" ? motd.heading : motd.footer) = words;
        } else if (!motd.truncated && motd.lines < kNoticeLines && motd.text.size() + words.size() < kNoticeBytes) {
            if (motd.lines++) motd.text += '\n';
            motd.text += words;
        } else {
            motd.truncated = true;
        }
    } else if (cmd == "ERROR" || cmd == "464" || cmd == "465") {
        std::lock_guard<std::mutex> lk(mu);
        if (cmd != "ERROR" || last_error.empty()) last_error = last.empty() ? "server error" : text::from_wire(last);
    } else if (cmd == "JOIN" && args.size() > 1) {
        std::string who, where;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!is_me(sender)) {
                if (!is_here(args[1]) || members.size() >= kMaxMembers) return;
                who = shown(sender);
                where = channel;
                RemoteMember m;
                m.nick = who;
                members[vchat::ascii_lower(who)] = std::move(m);
            }
        }
        if (who.empty()) return we_joined(args[1]);
        {
            // Tell newcomers our avatar and place directly, matching V-Chat 2.0 (see fill_tx).
            std::lock_guard<std::mutex> lk(out_mu);
            if (newcomers.size() < kMaxMembers) newcomers.push_back(sender);
        }
        ClientEvent ev;
        ev.kind = "arrived";
        ev.who = who;
        ev.channel = where;
        event(std::move(ev));
    } else if (cmd == "353" && args.size() >= 5) {
        std::lock_guard<std::mutex> lk(mu);
        if (!is_here(args[args.size() - 2])) return;
        for (size_t i = 0; i < last.size() && members.size() < kMaxMembers;) {
            i = last.find_first_not_of(' ', i);
            if (i == std::string::npos) break;
            const size_t end = std::min(last.find(' ', i), last.size());
            const size_t start = std::min(last.find_first_not_of("@+%&~.", i), end);
            const std::string name = last.substr(start, end - start);
            i = end;
            if (name.empty() || is_me(name)) continue;
            RemoteMember m;
            m.nick = shown(name);
            members.emplace(vchat::ascii_lower(m.nick), m);
        }
    } else if ((cmd == "PART" || cmd == "KICK") && args.size() > 1) {
        const bool kick = cmd == "KICK" && args.size() > 2;
        ClientEvent ev;
        ev.kind = "left";
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!is_here(args[1])) return;                  // the echo of a channel we moved on from
            const std::string& who = kick ? args[2] : sender;
            ev.channel = channel;
            if (is_me(who)) {
                joined = false;
                members.clear();
                if (kick) ev.text = shown(sender) + " sent us out: " + text::from_wire(last);
            } else {
                ev.who = shown(who);
                members.erase(vchat::ascii_lower(ev.who));
            }
        }
        event(std::move(ev));
    } else if (cmd == "QUIT") {
        std::string who;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (is_me(sender)) return;
            who = shown(sender);
            members.erase(vchat::ascii_lower(who));
        }
        event("left", who, text::from_wire(last));
    } else if (cmd == "NICK" && args.size() > 1) {
        std::string who, now;
        {
            std::lock_guard<std::mutex> lk(mu);
            who = shown(sender);
            now = shown(args[1]);
            if (is_me(sender)) {
                nick = now;
            } else {
                const auto it = members.find(vchat::ascii_lower(who));
                if (it != members.end()) {
                    RemoteMember m = std::move(it->second);
                    m.nick = now;
                    members.erase(it);
                    members[vchat::ascii_lower(now)] = std::move(m);
                }
            }
        }
        event("renamed", who, now);
    } else if ((cmd == "332" || cmd == "TOPIC") && args.size() >= 3) {
        const auto world = chatproto::topic_world(text::from_wire(last));
        if (!world) return;
        {
            std::lock_guard<std::mutex> lk(mu);
            if (!is_here(args[args.size() - 2]) || same(topic_world, *world)) return;
            topic_world = *world;
        }
        ClientEvent ev;
        ev.kind = "world";
        ev.world = *world;
        ev.text = "Channel topic selects world " + *world;
        event(std::move(ev));
        if (owner.on_topic_world) owner.on_topic_world(*world);
    } else if ((cmd == "PRIVMSG" || cmd == "NOTICE") && args.size() >= 3) {
        handle_message(sender, args[1], args[2], cmd == "NOTICE");
    } else if (cmd == "401" || cmd == "403" || cmd == "404" || cmd == "405" || cmd == "437" || cmd == "461" ||
               cmd == "438" || cmd == "471" || cmd == "473" || cmd == "474" || cmd == "475" || cmd == "476" || cmd == "477" ||
               cmd == "479" || cmd == "489") {
        std::string words = text::from_wire(last);
        {
            std::lock_guard<std::mutex> lk(mu);
            if (args.size() > 3) {
                const std::string about = shown(args[2]);
                words = about + ": " + words;
                if (same(about, wanted_channel)) {
                    last_refusal = text::from_wire(last);
                    wanted_channel.clear();
                }
            }
        }
        event("refused", "", words);
    }
}

void IrcSession::Impl::handle_message(const std::string& sender_bytes, const std::string& target_bytes,
                                      const std::string& body, bool is_notice) {
    std::string sender, my_channel_bytes, server_name;
    bool to_me = false, from_me = false;
    {
        std::lock_guard<std::mutex> lk(mu);
        sender = shown(sender_bytes);
        from_me = same(sender, nick);
        to_me = !is_channel(target_bytes);
        server_name = params.server;
        if (joined) my_channel_bytes = as_spelled(channel);
        if (!to_me && (!joined || !same(shown(target_bytes), channel))) return;
    }

    if (const auto ctcp = chatproto::split_ctcp(reinterpret_cast<const uint8_t*>(body.data()), body.size())) {
        if (ctcp->tag == chatproto::kCtcpTag) {
            if (sender.empty() || from_me) return;
            const auto note = chatproto::decode(ctcp->data, sender_bytes, to_me ? my_channel_bytes : target_bytes);
            if (!note) return;
            ClientEvent appeared;
            {
                std::lock_guard<std::mutex> lk(mu);
                const std::string key = vchat::ascii_lower(sender);
                if (!joined || (!members.count(key) && members.size() >= kMaxMembers)) return;
                RemoteMember& m = members[key];
                if (m.nick.empty()) m.nick = sender;
                m.uses_vchat = true;
                if (const auto* place = std::get_if<chatproto::Place>(&*note)) {
                    if (!m.place) {
                        appeared.kind = "appeared";
                        appeared.who = sender;
                        appeared.x = place->x;
                        appeared.y = place->y;
                        appeared.z = place->z;
                        appeared.has_pos = true;
                    }
                    m.place = *place;
                } else if (const auto* av = std::get_if<chatproto::AvatarNote>(&*note)) {
                    m.avatar_private = av->is_private;
                    if (!av->file.empty()) m.avatar_file = text::from_wire(av->file, {params.code_page});
                    else if (av->is_private) m.avatar_file = "Default.png";
                }
            }
            if (!appeared.kind.empty()) event(std::move(appeared));
        } else if (ctcp->tag == "ACTION") {
            std::string words;
            {
                std::lock_guard<std::mutex> lk(mu);
                words = heard(bytes_of(ctcp->data));
            }
            const auto& known = chatproto::kGestureActions;
            const bool is_gesture = std::any_of(known.begin(), known.end(), [&](const char* g) { return words == g; });
            ClientEvent ev;
            ev.who = sender;
            if (is_gesture) {
                std::lock_guard<std::mutex> lk(mu);
                const auto it = members.find(vchat::ascii_lower(sender));
                if (it != members.end() && !it->second.ignored) {
                    it->second.last_gesture = words;
                    it->second.active_gesture_name = words;
                    it->second.gesture_started = Clock::now();
                    it->second.gesture_active = true;
                }
                ev.kind = "gesture";
                ev.gesture = words;
            } else {
                ev.kind = "action";
                ev.text = words;
            }
            event(std::move(ev));
        } else if ((ctcp->tag == "VERSION" || ctcp->tag == "PING") && !is_notice && !sender_bytes.empty()) {
            {
                // Answers go out in turn, and only a few, or a stranger could make us flood the server.
                std::lock_guard<std::mutex> lk(out_mu);
                if (waiting.size() > 3) return;
            }
            const std::string answer = ctcp->tag == "PING"
                ? bytes_of(chatproto::ctcp("PING", ctcp->data))
                : std::string("\x01" "VERSION OpenVChat SDL3 Client (V-Chat 2.0 protocol)\x01");
            send_in_turn("NOTICE " + sender_bytes + " :" + answer);
        }
        return;
    }

    ClientEvent ev;
    ev.kind = is_notice ? "notice" : to_me ? "whisper" : "said";
    ev.who = is_notice && sender.empty() ? server_name : sender;
    {
        std::lock_guard<std::mutex> lk(mu);
        if (ev.kind == "whisper") ev.to = nick;
        ev.text = is_notice ? text::from_wire(body, {params.code_page}) : heard(body);
        if (!to_me) ev.channel = channel;
    }
    event(std::move(ev));
}

void IrcSession::note(const std::string& kind, const std::string& words) {
    impl_->event(kind.c_str(), "", words);
}

IrcSession::Phase IrcSession::phase() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->phase;
}

bool IrcSession::is_joined() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->joined;
}

bool IrcSession::is_joining() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return !impl_->wanted_channel.empty();
}

std::string IrcSession::last_error() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->last_error;
}

std::string IrcSession::last_refusal() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->last_refusal;
}

std::string IrcSession::untrusted_certificate() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->untrusted;
}

std::string IrcSession::nick() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->nick;
}

std::string IrcSession::server() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->params.server;
}

int IrcSession::port() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->params.port;
}

std::string IrcSession::channel() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->channel;
}

std::string IrcSession::topic_world_name() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->topic_world;
}

MessageOfTheDay IrcSession::message_of_the_day() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->motd;
}

std::string IrcSession::avatar_file() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->avatar;
}

chatproto::Place IrcSession::my_place() const {
    std::lock_guard<std::mutex> lk(impl_->mu);
    return impl_->me;
}

std::vector<RemoteMember> IrcSession::members() const {
    std::vector<RemoteMember> out;
    {
        std::lock_guard<std::mutex> lk(impl_->mu);
        out.reserve(impl_->members.size());
        for (const auto& [_, m] : impl_->members) out.push_back(m);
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
