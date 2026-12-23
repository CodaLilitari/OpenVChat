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

#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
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
    // For names that come from other people (a channel's topic, a portal): only a world that is in the
    // V-Chat folder, never a path, which could lead anywhere, other computers included.
    bool load_world_named(const std::string& world_name, std::string* err_out = nullptr);
    bool switch_renderer(RendererMode mode, std::string* err_out = nullptr);

    // Step one frame (input, network events, agent commands, scene tick, render).
    // Returns false when quit requested.
    bool step_frame(float dt_seconds = 0.016f);

    // Run until quit or cfg.max_frames reached.
    int run();

    // As if this folder had been chosen in the window for V-Chat's files.
    void use_folder(const std::string& path);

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
    float display_scale() const;
    void destroy_window();
    void refresh_world_list();
    void refresh_asset_inventory();
    void persist_config_if_interactive();
    void begin_asset_import(const std::string& source_path);
    void poll_pending_dialogs_and_imports();
    void open_folder_dialog(int kind);
    void open_archive_dialog();
    void handle_sdl_events(bool& running);
    // Which link of the world is at this place in the window? -1 for none, or if a panel is in front of it.
    int link_at(float x, float y) const;
    void update_movement(float dt);
    void sync_irc_events();
    void handle_chat_command(const std::string& input);
    void gesture(const std::string& name);
    IrcSession::ConnectParams connect_params() const;
    void connect_from_settings();
    void activate_hotlink(int hotlink_idx);
    void open_web_link(const std::string& address);
    void open_gamepad_if_available();
    RenderCamera active_camera() const;
    void stand_at_entry();
    void go_to_entry();
    void walk_up_to(const RemoteMember& member);
    void tell_place();                          // to the others in our channel
    void set_avatar(const std::string& avatar_file);
    std::vector<AvatarBillboard> build_billboards() const;
    std::string build_state_json() const;
    void handle_agent_command(const std::string& body_json, AgentReply& reply);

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

    // On the way through a portal: we go once its channel has let us in.
    struct Travel {
        std::string channel;
        std::string world;
        std::optional<std::array<double, 6>> destination;
        std::chrono::steady_clock::time_point until;
    };
    void arrive(const Travel& travel);
    void stand_at(const std::array<double, 6>& destination);
    std::optional<Travel> travel_;
    std::optional<Travel> arrived_;             // the topic may still name another world for it
    std::string travel_problem_;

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
