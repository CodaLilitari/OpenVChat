// OpenVChat SDL3 Client — Configuration parsing and INI persistence.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "config.hpp"

#include "irc_session.hpp"
#include "originals_setup.hpp"
#include "text.hpp"
#include "vchat/binary.hpp"
#include "vchat/letters.hpp"

#include <SDL3/SDL_keyboard.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace openvchat {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

SDL_Scancode parse_scancode(const std::string& name, SDL_Scancode fallback) {
    SDL_Scancode sc = SDL_GetScancodeFromName(name.c_str());
    return (sc != SDL_SCANCODE_UNKNOWN) ? sc : fallback;
}

std::string server_key(const std::string& host, int port) {
    return vchat::ascii_lower(host) + ":" + std::to_string(port) + " ";
}

std::string scancode_name(SDL_Scancode sc) {
    const char* n = SDL_GetScancodeName(sc);
    return (n && *n) ? std::string(n) : "Unknown";
}

// "auto", "1251" or "cp1251"
int parse_code_page(const std::string& name) {
    const int page = std::atoi(name.c_str() + (vchat::ascii_lower(name).rfind("cp", 0) == 0 ? 2 : 0));
    return vchat::letters::known(page) ? page : 0;
}

} // namespace

ClientConfig ClientConfig::from_args(int argc, char** argv) {
    ClientConfig cfg;

    // Pre-scan for --headless and --config so interactive launches automatically load
    // the shared user openvchat.ini while headless automated runs stay isolated.
    bool is_headless = false;
    std::string explicit_config;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--headless") is_headless = true;
        else if (arg == "--config" && i + 1 < argc) explicit_config = argv[++i];
    }

    if (!explicit_config.empty()) {
        cfg.config_path = explicit_config;
        (void)cfg.load_ini(explicit_config);
    } else if (!is_headless) {
        cfg.config_path = default_config_path();
        (void)cfg.load_ini(cfg.config_path);
    }

    if (const char* env_orig = std::getenv("OPENVCHAT_ORIGINALS")) {
        if (*env_orig) cfg.vchat_root = env_orig;
    }
    // On the command line, other users of this computer could read it.
    if (const char* token = std::getenv("OPENVCHAT_AGENT_TOKEN")) cfg.agent_token = token;
    std::string pin;

    auto next_arg = [&](int& i) -> std::string {
        if (i + 1 < argc) return std::string(argv[++i]);
        return {};
    };

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--vchat-root" || arg == "--worlds-root") {
            cfg.vchat_root = next_arg(i);
        } else if (arg == "--world") {
            cfg.initial_world = next_arg(i);
        } else if (arg == "--hd-pack") {
            cfg.hd_pack_dir = next_arg(i);
        } else if (arg == "--server") {
            cfg.server = next_arg(i);
        } else if (arg == "--port") {
            cfg.port = std::atoi(next_arg(i).c_str());
        } else if (arg == "--tls") {
            cfg.tls = true;
            if (cfg.port == 6667) cfg.port = 6697;
        } else if (arg == "--tls-pin") {
            pin = next_arg(i);
        } else if (arg == "--password") {
            cfg.server_password = next_arg(i);
        } else if (arg == "--nick") {
            cfg.nick = next_arg(i);
        } else if (arg == "--channel") {
            cfg.channel = next_arg(i);
        } else if (arg == "--code-page") {
            const std::string page = next_arg(i);
            cfg.code_page = parse_code_page(page);
            if (cfg.code_page == 0 && page != "auto") {
                std::cerr << "openvchat-client: there is no code page " << page << "; it is auto, 874 or 1250 to 1258\n";
            }
        } else if (arg == "--avatar") {
            cfg.avatar = next_arg(i);
        } else if (arg == "--avatar-password") {
            (void)next_arg(i);                  // no longer needed: the file itself has the password
        } else if (arg == "--renderer") {
            const std::string m = vchat::ascii_lower(next_arg(i));
            cfg.renderer = (m == "classic") ? RendererMode::Classic : RendererMode::Modern;
        } else if (arg == "--no-palette") {
            cfg.classic_palette = false;
        } else if (arg == "--msaa") {
            cfg.msaa_samples = std::atoi(next_arg(i).c_str());
        } else if (arg == "--width") {
            cfg.width = std::atoi(next_arg(i).c_str());
            cfg.exact_size = true;
        } else if (arg == "--height") {
            cfg.height = std::atoi(next_arg(i).c_str());
            cfg.exact_size = true;
        } else if (arg == "--mute") {
            cfg.muted = true;
        } else if (arg == "--agent-port") {
            cfg.agent_port = std::atoi(next_arg(i).c_str());
        } else if (arg == "--agent-token") {
            cfg.agent_token = next_arg(i);
        } else if (arg == "--headless") {
            cfg.headless = true;
        } else if (arg == "--screenshot") {
            cfg.screenshot_path = next_arg(i);
        } else if (arg == "--frames") {
            cfg.max_frames = std::atoi(next_arg(i).c_str());
        } else if (arg == "--tts") {
            cfg.accessibility.tts_enabled = true;
        } else if (arg == "--no-announce-gestures") {
            cfg.accessibility.announce_gestures = false;
        } else if (arg == "--high-contrast") {
            cfg.accessibility.high_contrast = true;
        } else if (arg == "--ui-scale") {
            cfg.accessibility.ui_scale = std::strtof(next_arg(i).c_str(), nullptr);
        } else if (arg == "--sr-transcript") {
            cfg.accessibility.transcript_path = next_arg(i);
        } else if (arg == "--config") {
            (void)next_arg(i);                  // read above, so that every other option wins over it
        } else {
            std::cerr << "openvchat-client: unknown option " << arg << " (see --help)\n";
        }
    }
    if (!pin.empty()) cfg.pin_certificate(cfg.server, cfg.port, pin);
    if (cfg.nick.empty()) cfg.nick = guest_nick();
    if (cfg.renderer == RendererMode::Classic && !cfg.exact_size && !cfg.headless) {
        cfg.width = 884;                        // V-Chat's own
        cfg.height = 681;
    }

    // On interactive first launch, auto-detect an installed Microsoft V-Chat 2.0 folder if present.
    if (!cfg.headless && cfg.vchat_root.empty()) {
        const auto found = detect_vchat_installs();
        if (!found.empty()) {
            cfg.vchat_root = found.front();
        }
    }
    return cfg;
}

bool ClientConfig::load_ini(const std::string& path) {
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = trim(line.substr(0, eq));
        const std::string v = trim(line.substr(eq + 1));
        if (k == "vchat_root") vchat_root = v;
        else if (k == "vchat_binaries_dir") vchat_binaries_dir = v;
        else if (k == "hd_pack_dir") hd_pack_dir = v;
        else if (k == "server") server = v;
        else if (k == "port") port = std::atoi(v.c_str());
        else if (k == "tls") tls = (v == "1" || v == "true");
        else if (k == "trusted_certificate") {
            const size_t space = v.find(' ');
            if (space != std::string::npos) trusted_certificates.push_back(v);
        }
        else if (k == "nick") nick = v;
        else if (k == "channel") channel = v;
        else if (k == "avatar") avatar = v;
        else if (k == "renderer") renderer = (vchat::ascii_lower(v) == "classic") ? RendererMode::Classic : RendererMode::Modern;
        else if (k == "classic_palette") classic_palette = (v != "0" && v != "false");
        else if (k == "classic_transcript_height") classic_transcript_height = std::clamp(std::atoi(v.c_str()), 0, 600);
        else if (k == "msaa_samples") msaa_samples = std::atoi(v.c_str());
        else if (k == "master_volume") master_volume = std::strtof(v.c_str(), nullptr);
        else if (k == "muted") muted = (v == "1" || v == "true");
        else if (k == "utf8_chat") utf8_chat = (v != "0" && v != "false");
        else if (k == "code_page") code_page = parse_code_page(v);
        else if (k == "emoji_tone") emoji_tone = std::clamp(std::atoi(v.c_str()), 0, 5);
        else if (k == "recent_emoji") {
            std::istringstream all(text::valid_utf8(v));
            for (std::string one; all >> one && recent_emoji.size() < 50;) recent_emoji.push_back(one);
        }
        else if (k == "key_move_forward") keys.move_forward = parse_scancode(v, keys.move_forward);
        else if (k == "key_move_backward") keys.move_backward = parse_scancode(v, keys.move_backward);
        else if (k == "key_turn_left") keys.turn_left = parse_scancode(v, keys.turn_left);
        else if (k == "key_turn_right") keys.turn_right = parse_scancode(v, keys.turn_right);
        else if (k == "key_strafe_left") keys.strafe_left = parse_scancode(v, keys.strafe_left);
        else if (k == "key_strafe_right") keys.strafe_right = parse_scancode(v, keys.strafe_right);
        else if (k == "key_move_up") keys.move_up = parse_scancode(v, keys.move_up);
        else if (k == "key_move_down") keys.move_down = parse_scancode(v, keys.move_down);
        else if (k == "key_toggle_camera") keys.toggle_camera = parse_scancode(v, keys.toggle_camera);
        else if (k == "key_toggle_renderer") keys.toggle_renderer = parse_scancode(v, keys.toggle_renderer);
        else if (k == "a11y_tts") accessibility.tts_enabled = (v == "1" || v == "true");
        else if (k == "a11y_announce_gestures") accessibility.announce_gestures = (v != "0" && v != "false");
        else if (k == "a11y_announce_arrivals") accessibility.announce_arrivals = (v != "0" && v != "false");
        else if (k == "a11y_high_contrast") accessibility.high_contrast = (v == "1" || v == "true");
        else if (k == "a11y_ui_scale") accessibility.ui_scale = std::strtof(v.c_str(), nullptr);
    }
    return true;
}

bool ClientConfig::save_ini(const std::string& path) const {
    std::error_code ec;
    const std::filesystem::path p(path);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    out << "vchat_root=" << vchat_root << "\n"
        << "vchat_binaries_dir=" << vchat_binaries_dir << "\n"
        << "hd_pack_dir=" << hd_pack_dir << "\n"
        << "server=" << server << "\n"
        << "port=" << port << "\n"
        << "tls=" << (tls ? 1 : 0) << "\n"
        << "nick=" << text::one_line(nick) << "\n"
        << "channel=" << channel << "\n"
        << "avatar=" << avatar << "\n"
        << "renderer=" << (renderer == RendererMode::Classic ? "classic" : "modern") << "\n"
        << "classic_palette=" << (classic_palette ? 1 : 0) << "\n"
        << "classic_transcript_height=" << classic_transcript_height << "\n"
        << "msaa_samples=" << msaa_samples << "\n"
        << "master_volume=" << master_volume << "\n"
        << "muted=" << (muted ? 1 : 0) << "\n"
        << "utf8_chat=" << (utf8_chat ? 1 : 0) << "\n"
        << "code_page=" << code_page << "\n"
        << "emoji_tone=" << emoji_tone << "\n"
        << "key_move_forward=" << scancode_name(keys.move_forward) << "\n"
        << "key_move_backward=" << scancode_name(keys.move_backward) << "\n"
        << "key_turn_left=" << scancode_name(keys.turn_left) << "\n"
        << "key_turn_right=" << scancode_name(keys.turn_right) << "\n"
        << "key_strafe_left=" << scancode_name(keys.strafe_left) << "\n"
        << "key_strafe_right=" << scancode_name(keys.strafe_right) << "\n"
        << "key_move_up=" << scancode_name(keys.move_up) << "\n"
        << "key_move_down=" << scancode_name(keys.move_down) << "\n"
        << "key_toggle_camera=" << scancode_name(keys.toggle_camera) << "\n"
        << "key_toggle_renderer=" << scancode_name(keys.toggle_renderer) << "\n"
        << "a11y_tts=" << (accessibility.tts_enabled ? 1 : 0) << "\n"
        << "a11y_announce_gestures=" << (accessibility.announce_gestures ? 1 : 0) << "\n"
        << "a11y_announce_arrivals=" << (accessibility.announce_arrivals ? 1 : 0) << "\n"
        << "a11y_high_contrast=" << (accessibility.high_contrast ? 1 : 0) << "\n"
        << "a11y_ui_scale=" << accessibility.ui_scale << "\n";
    for (const auto& c : trusted_certificates) out << "trusted_certificate=" << c << "\n";
    if (!recent_emoji.empty()) {
        out << "recent_emoji=";
        for (const auto& e : recent_emoji) out << e << ' ';
        out << "\n";
    }
    return true;
}

std::string ClientConfig::pinned_certificate(const std::string& host, int tcp_port) const {
    const std::string key = server_key(host, tcp_port);
    for (const auto& c : trusted_certificates) {
        if (vchat::ascii_lower(c).rfind(key, 0) == 0) return c.substr(key.size());
    }
    return {};
}

void ClientConfig::pin_certificate(const std::string& host, int tcp_port, const std::string& sha256) {
    if (sha256.empty()) return;
    const std::string key = server_key(host, tcp_port);
    auto& all = trusted_certificates;
    all.erase(std::remove_if(all.begin(), all.end(), [&](const std::string& c) {
        return vchat::ascii_lower(c).rfind(key, 0) == 0;
    }), all.end());
    all.push_back(key + text::one_line(sha256));
}

bool running_on_wine() {
#ifdef _WIN32
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
#else
    return false;
#endif
}

} // namespace openvchat
