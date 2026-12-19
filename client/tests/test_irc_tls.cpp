// Native IrcSession exercised by test_irc_tls.py on a temporary loopback server.
// Apache-2.0 with the OpenVChat AI Attribution Addendum.
#include "irc_session.hpp"
#include <cstdio>
#include <cstdlib>
#include <future>

int main(int argc, char** argv) {
    if (argc != 4) return 2;
    openvchat::IrcSession session;
    openvchat::IrcSession::ConnectParams cfg;
    cfg.port = std::atoi(argv[1]);
    cfg.server = argv[2];
    cfg.nick = "TestGuest";
    cfg.tls = true;
    cfg.timeout_ms = 3500;
    std::string error;
    const std::string mode = argv[3];
    if (mode == "handshake" || mode == "welcome" || mode == "join") {
        auto pending = session.login_candidate();
        auto done = std::async(std::launch::async, [&] {
            return pending->connect(cfg, &error) && pending->join("#Lobby", 3500, &error);
        });
        // The local fixture releases this barrier at the requested phase.
        if (std::getchar() != '\n' || session.is_connected() || session.is_joined()) return 1;
        if (pending->is_connected() != (mode == "join")) return 1;
        pending->cancel_login();
        if (done.wait_for(std::chrono::milliseconds(1500)) != std::future_status::ready ||
            done.get()) return 1;
        pending.reset();
        return session.channel().empty() && session.latest_event_seq() == 0 ? 0 : 1;
    }
    const bool accept = mode == "accept";
    for (int i = 0; i < (accept ? 3 : 1); ++i) {
        if (!session.connect(cfg, &error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return !accept && error.find("TLS certificate rejected") != std::string::npos ? 0 : 1;
        }
        if (!accept || !session.join("#Lobby", 3500, &error)) return 1;
        using State = openvchat::MessageOfTheDay::State;
        const auto notice = session.message_of_the_day();
        if (i == 0) {
            if (notice.state != State::Complete || notice.heading != "News" || notice.lines != 3 ||
                notice.text != "Caf\xc3\xa9\n\n100% ## local" || notice.footer != "End of notice" ||
                notice.truncated || !session.request_motd()) return 1;
        } else if (i == 1) {
            if (notice.state != State::Missing || !notice.text.empty() ||
                notice.footer != "No notice today") return 1;
        } else if (notice.state != State::Waiting || !notice.text.empty()) return 1;
        if (!session.say("test message")) return 1;
        bool received = false;
        for (int n = 0; n < 300 && !received; ++n) {
            for (const auto& e : session.events_since(0))
                if (e.kind == "said" && e.who == "Neighbor" && e.text == std::to_string(i)) received = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!received) return 1;
        if (i == 0) {
            const auto updated = session.message_of_the_day();
            if (updated.heading != "Updated" || updated.state != State::Complete ||
                !updated.truncated || updated.lines != 256 || updated.footer != "End of update") return 1;
        }
        session.disconnect();
        if (!session.channel().empty() || session.is_connected() || session.is_joined() ||
            !session.members().empty()) return 1;
        if (session.message_of_the_day().state != State::Waiting) return 1;
    }
    return 0;
}
