// OpenVChat SDL3 Client — Configuration and rebindable input bindings.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"

#include <SDL3/SDL_scancode.h>
#include <SDL3/SDL_gamepad.h>

#include <string>
#include <vector>

namespace openvchat {

enum class RendererMode {
    Classic,
    Modern
};

struct KeyBindings {
    SDL_Scancode move_forward = SDL_SCANCODE_W;
    SDL_Scancode move_backward = SDL_SCANCODE_S;
    SDL_Scancode turn_left = SDL_SCANCODE_A;
    SDL_Scancode turn_right = SDL_SCANCODE_D;
    SDL_Scancode strafe_left = SDL_SCANCODE_Q;
    SDL_Scancode strafe_right = SDL_SCANCODE_E;
    SDL_Scancode move_up = SDL_SCANCODE_PAGEUP;
    SDL_Scancode move_down = SDL_SCANCODE_PAGEDOWN;
    SDL_Scancode toggle_camera = SDL_SCANCODE_TAB;
    SDL_Scancode toggle_renderer = SDL_SCANCODE_F2;
    SDL_Scancode focus_chat = SDL_SCANCODE_RETURN;
    SDL_Scancode gesture_wave = SDL_SCANCODE_1;
    SDL_Scancode gesture_happy = SDL_SCANCODE_2;
    SDL_Scancode gesture_flirt = SDL_SCANCODE_3;
    SDL_Scancode gesture_shrug = SDL_SCANCODE_4;
    SDL_Scancode gesture_sad = SDL_SCANCODE_5;
    SDL_Scancode gesture_angry = SDL_SCANCODE_6;
    SDL_Scancode gesture_silly = SDL_SCANCODE_7;
};

struct ClientConfig {
    std::string vchat_root;           // Path to user's V-Chat install (Worlds/, NewWorlds/, Shared/)
    std::string vchat_binaries_dir;   // Optional folder holding verified V-Chat binaries (DLLs/EXEs)
    std::string config_path;          // Path to shared openvchat.ini (empty = default_config_path())
    std::string initial_world;        // Optional world name or folder path
    std::string hd_pack_dir;          // Optional HD 32-bit PNG textures/avatars override folder
    std::string server;               // IRC server host
    int port = 6667;
    bool tls = false;                 // IRC over TLS (typically port 6697)
    std::vector<std::string> trusted_certificates;  // "host:port sha256", accepted though nobody vouches
    std::string server_password;
    std::string nick;                 // empty until someone chooses one: then a guest name is made up
    std::string channel = "#V-ChatLobby";
    std::string avatar = "Default.png";
    bool utf8_chat = true;            // false: only letters that the original V-Chat can show
    int code_page = 0;                // the original V-Chat's alphabet here, such as 1251; 0: see vchat/letters.hpp
    int emoji_tone = 0;               // the picker's skin tone: 0 yellow, 1 light to 5 dark
    std::vector<std::string> recent_emoji;          // the latest first

    RendererMode renderer = RendererMode::Modern;
    bool classic_palette = true;      // Apply world.pal quantization in Classic backend
    int classic_transcript_height = 0; // Of the Classic window's chat, at scale 1. 0: as the original has it
    int msaa_samples = 4;             // 1, 2, or 4 in Modern SDL3 GPU backend
    int width = 1280;
    int height = 720;
    bool exact_size = false;          // asked for on the command line, so not adapted to the screen
    float master_volume = 0.75f;
    bool muted = false;

    int agent_port = 0;               // Loopback HTTP agent bridge port (0 = disabled)
    std::string agent_token;          // Optional bearer token (or OPENVCHAT_AGENT_TOKEN)
    bool headless = false;            // Offscreen mode (for automated tests / headless agents)
    std::string screenshot_path;      // If set in headless mode, render one frame & save PNG
    int max_frames = 0;               // Stop after N frames if > 0

    KeyBindings keys;
    AccessibilitySettings accessibility;

    static ClientConfig from_args(int argc, char** argv);
    bool load_ini(const std::string& path);
    bool save_ini(const std::string& path) const;

    std::string pinned_certificate(const std::string& host, int tcp_port) const;
    void pin_certificate(const std::string& host, int tcp_port, const std::string& sha256);
};

// The Windows program on Linux or a Mac, with Wine in between. Some things look or work differently there.
bool running_on_wine();

} // namespace openvchat
