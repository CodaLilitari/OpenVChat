// OpenVChat SDL3 Client — Core application controller (interactive + headless + Lane C bridge).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"
#include "agent_bridge.hpp"
#include "audio.hpp"
#include "config.hpp"
#include "irc_session.hpp"
#include "renderer.hpp"
#include "scene.hpp"
#include "ui_imgui.hpp"

#include <SDL3/SDL.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace openvchat {

class ClientApp {
public:
    ClientApp() = default;
    ~ClientApp();

    ClientApp(const ClientApp&) = delete;
    ClientApp& operator=(const ClientApp&) = delete;

    bool init(const ClientConfig& cfg, std::string* err_out = nullptr);
    void shutdown();

    bool load_world(const std::string& world_path_or_name, std::string* err_out = nullptr);
    bool switch_renderer(RendererMode mode, std::string* err_out = nullptr);

    // Step one frame (input, network events, agent commands, scene tick, render).
    // Returns false when quit requested.
    bool step_frame(float dt_seconds = 0.016f);

    // Run until quit or cfg.max_frames reached.
    int run();

    // Direct accessors for tests & inspection.
    const ClientConfig& config() const { return cfg_; }
    WorldScene& scene() { return scene_; }
    IrcSession& irc() { return irc_; }
    AudioEngine& audio() { return audio_; }
    IRenderer* renderer() { return renderer_.get(); }
    AgentBridge& agent_bridge() { return agent_bridge_; }
    AccessibilityManager& accessibility() { return a11y_; }
    RenderCamera camera() const { return active_camera(); }

    bool save_screenshot(const std::string& png_path);

private:
    bool create_window_for_mode(RendererMode mode, std::string* err_out);
    void destroy_window();
    void refresh_world_list();
    void handle_sdl_events(bool& running);
    void update_movement(float dt);
    void sync_irc_events();
    void handle_chat_command(const std::string& input);
    void activate_hotlink(int hotlink_idx);
    void open_gamepad_if_available();
    RenderCamera active_camera() const;
    std::vector<AvatarBillboard> build_billboards() const;
    std::string build_state_json() const;
    void handle_agent_command(const std::string& body_json, int& status_code, std::string& resp_json);

    ClientConfig cfg_;
    bool sdl_inited_ = false;
    SDL_Window* window_ = nullptr;
    SDL_Gamepad* gamepad_ = nullptr;
    std::unique_ptr<IRenderer> renderer_;
    WorldScene scene_;
    IrcSession irc_;
    AudioEngine audio_;
    ClientUi ui_;
    AgentBridge agent_bridge_;
    AccessibilityManager a11y_;

    RenderCamera avatar_cam_;
    RenderCamera overview_cam_;
    bool overview_mode_ = false;
    bool mouse_looking_ = false;

    std::vector<std::string> discovered_worlds_;
    std::vector<ClientEvent> chat_log_;
    uint64_t last_seen_event_ = 0;
    std::string hovered_status_;
    int hovered_hotlink_ = -1;
    std::string pending_topic_world_;
    std::mutex topic_mu_;

    // Cooldown so a walk-in portal doesn't re-trigger continuously.
    std::chrono::steady_clock::time_point last_portal_time_{};
    std::chrono::steady_clock::time_point last_collide_sfx_{};
    float elapsed_ = 0.0f;
    bool quit_requested_ = false;
};

} // namespace openvchat
