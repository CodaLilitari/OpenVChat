// OpenVChat SDL3 Client — Core application controller (interactive + headless + Lane C bridge).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"
#include "agent_bridge.hpp"
#include "audio.hpp"
#include "config.hpp"
#include "irc_session.hpp"
#include "originals_setup.hpp"
#include "renderer.hpp"
#include "scene.hpp"
#include "ui_imgui.hpp"

#include <SDL3/SDL.h>

#include <atomic>
#include <chrono>
#include <memory>
#ifndef __EMSCRIPTEN__
#include <future>
#endif
#include <mutex>
#include <string>
#include <thread>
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
    IrcSession& irc() { return *irc_; }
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
    void refresh_asset_inventory();
    void persist_config_if_interactive();
    void begin_asset_import(const std::string& source_path);
    void poll_pending_dialogs_and_imports();
    void open_folder_dialog(int kind);
    void open_archive_dialog();
    void handle_sdl_events(bool& running);
    void update_movement(float dt);
    void sync_irc_events();
    void handle_chat_command(const std::string& input);
    void gesture(const std::string& name);
    void report_error(const std::string& error);
    void activate_hotlink(int hotlink_idx);
    void open_gamepad_if_available();
    RenderCamera active_camera() const;
    void go_to_entry();
    void move_to_member(const RemoteMember& member);
    void announce_position();
    std::vector<AvatarBillboard> build_billboards() const;
    std::string build_state_json() const;
    void handle_agent_command(const std::string& body_json, int& status_code, std::string& resp_json);

    ClientConfig cfg_;
    bool sdl_inited_ = false;
    SDL_Window* window_ = nullptr;
    SDL_Gamepad* gamepad_ = nullptr;
    std::unique_ptr<IRenderer> renderer_;
    WorldScene scene_;
    std::unique_ptr<IrcSession> irc_ = std::make_unique<IrcSession>();
#ifndef __EMSCRIPTEN__
    void begin_login(IrcSession::ConnectParams params, std::string channel);
    void cancel_login();
    void finish_login(bool wait);
    std::unique_ptr<IrcSession> candidate_;
    std::future<std::string> login_;
    bool cancel_requested_ = false;
#endif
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

    // Native SDL3 file/folder dialog + async archive import state
    AssetSetupUiState asset_setup_;
    std::mutex dialog_mu_;
    int pending_dialog_kind_ = 0; // 1 = vchat_root folder, 2 = hd_pack folder, 3 = archive/installer file
    std::string pending_dialog_path_;
    std::atomic<bool> import_running_{false};
    std::mutex import_mu_;
    bool import_finished_ = false;
    AssetImportOutcome import_outcome_;
    std::thread import_thread_;

    // Cooldown so a walk-in portal doesn't re-trigger continuously.
    std::chrono::steady_clock::time_point last_portal_time_{};
    std::chrono::steady_clock::time_point last_collide_sfx_{};
    float elapsed_ = 0.0f;
    bool quit_requested_ = false;
};

} // namespace openvchat
