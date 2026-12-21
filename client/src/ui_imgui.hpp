// OpenVChat SDL3 Client — Dear ImGui UI overlay (chat, members, gestures, portals, settings).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"
#include "config.hpp"
#include "irc_session.hpp"
#include "originals_setup.hpp"
#include "scene.hpp"

#include <functional>
#include <string>
#include <vector>

struct ImDrawData;

namespace openvchat {

struct AssetSetupUiState {
    bool open_on_start = false;
    bool busy = false;
    bool needs_inno_launcher = false;
    std::string installer_to_launch;
    std::string status_message;
    AssetInventory inventory;
};

struct UiCallbacks {
    std::function<void(const std::string& text)> on_send_chat;
    std::function<void(const std::string& nick, const std::string& text)> on_send_whisper;
    std::function<void(const std::string& gesture)> on_gesture;
    std::function<void(const std::string& world_path)> on_open_world;
    std::function<void(int hotlink_index)> on_activate_hotlink;
    std::function<void()> on_connect;
    std::function<void()> on_trust_certificate;
    std::function<void()> on_disconnect;
    std::function<void(const std::string& channel)> on_join_channel;
    std::function<void(RendererMode mode)> on_switch_renderer;
    std::function<void()> on_options_changed;
    std::function<void()> on_toggle_camera;
    std::function<void()> on_browse_vchat_folder;
    std::function<void()> on_browse_hd_pack_folder;
    std::function<void()> on_import_vchat_archive;
    std::function<void()> on_autodetect_vchat;
    std::function<void()> on_rescan_vchat;
    std::function<void(const std::string& installer_path)> on_launch_inno_installer;
    std::function<void(const std::string& url)> on_open_url;
};

class ClientUi {
public:
    ClientUi() = default;
    ~ClientUi();

    void init(bool headless, const std::string& settings_folder);
    void shutdown();

    bool wants_keyboard() const;
    bool wants_mouse() const;

    ImDrawData* build_frame(ClientConfig& cfg,
                            const WorldScene& scene,
                            const IrcSession& irc,
                            const char* active_renderer_name,
                            const std::string& hovered_status,
                            const std::vector<std::string>& discovered_worlds,
                            const std::vector<ClientEvent>& chat_log,
                            const std::vector<AccessibleAnnouncement>& a11y_log,
                            const AssetSetupUiState& asset_setup,
                            bool overview_camera,
                            const UiCallbacks& cb);

    void resync_paths(const ClientConfig& cfg);
    void open_asset_setup() { show_asset_setup_ = true; }

private:
    bool initialized_ = false;
    bool headless_ = false;
    std::string layout_file_;               // where the windows are; ImGui keeps only a pointer to it
    char chat_input_[512]{};
    char whisper_target_[64]{};
    char whisper_input_[256]{};
    char server_buf_[128]{};
    char nick_buf_[64]{};
    char channel_buf_[128]{};
    char avatar_buf_[128]{};
    char vchat_root_buf_[256]{};
    char hd_pack_buf_[256]{};
    bool buffers_synced_ = false;
    bool show_settings_ = false;
    bool show_worlds_ = false;
    bool show_connect_ = false;
    bool show_a11y_log_ = false;
    bool show_asset_setup_ = false;
    bool auto_opened_setup_ = false;
    bool applied_high_contrast_ = false;
    int rebinding_slot_ = -1;
};

} // namespace openvchat
