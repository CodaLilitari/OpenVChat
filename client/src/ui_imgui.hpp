// OpenVChat SDL3 Client — Dear ImGui UI overlay (chat, members, gestures, portals, settings).
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"
#include "classic_layout.hpp"
#include "config.hpp"
#include "irc_session.hpp"
#include "originals_setup.hpp"
#include "scene.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

struct ImDrawData;
struct ImFont;

namespace openvchat {

struct ClassicHistoryFile;
struct CustomAvatarDialog;
struct AvatarChooser;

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
    std::string connect_status;
    std::function<void()> on_cancel_connect;
    std::function<void()> on_disconnect;
    std::function<void(const std::string& channel)> on_join_channel;
    std::function<void(RendererMode mode)> on_switch_renderer;
    std::function<void()> on_options_changed;
    std::function<void()> on_toggle_camera;
    std::function<void()> on_go_to_entry;
    std::function<void(const RemoteMember&)> on_find_member;
    std::function<void(const std::string& nick, bool ignored)> on_set_ignored;
    std::function<void()> on_clear_history;
    std::function<void()> on_exit;
    std::function<void*()> portrait;
    std::function<void(const std::string&)> on_set_avatar;
    std::function<void(const std::string&)> on_avatar_files_changed;
    std::function<bool()> on_request_motd;
    std::function<bool(const std::string&)> on_change_nick;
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

    void init(bool headless, const std::string& config_path = {});
    void shutdown();

    bool wants_keyboard() const;
    bool wants_mouse() const;
    Pane classic_viewport() const { return classic_viewport_; }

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
    void focus_chat() { focus_chat_ = true; }
    void preview_gesture(const std::string& name);
    void offer_custom_avatar(const char* path);

private:
    void classic_frame(ClientConfig&, const WorldScene&, const IrcSession&,
                       const std::string&, const std::vector<ClientEvent>&, bool, const UiCallbacks&);
    void classic_transcript(const ClassicLayout&, const std::vector<ClientEvent>&,
                            bool connected, bool in_world, bool shortcuts, bool high_contrast);
    void classic_dialog_focus(bool& visible);
    void classic_dialog_size(float width, float height);
    void custom_avatar_dialog(ClientConfig&, const WorldScene&, const UiCallbacks&);
    std::shared_ptr<CustomAvatarDialog> custom_avatar_;
    void select_avatar_dialog(ClientConfig&, const WorldScene&, const UiCallbacks&);
    std::shared_ptr<AvatarChooser> chooser_;
    ImFont* classic_font_ = nullptr;
    ImFont* classic_chat_font_ = nullptr;
    ImFont* classic_bold_font_ = nullptr;
    ImFont* classic_info_font_ = nullptr;
    Pane classic_viewport_{};
    bool compact_metrics_ = false;
    float divider_grab_ = 0;
    std::string layout_file_;
    bool classic_style_ = false;
    bool classic_dialog_active_ = false;
    bool focus_chat_ = false;
    bool show_help_ = false, show_avatar_ = false;
    int help_target_ = -1;
    bool show_properties_ = false, show_enter_room_ = false, show_room_list_ = false;
    bool show_find_member_ = false, show_about_ = false;
    bool show_spectators_ = true, show_profile_ = false;
    bool show_motd_ = false, show_my_profile_ = false, profile_online_ = false;
    bool motd_request_failed_ = false, nick_request_failed_ = false;
    char profile_name_[64]{};
    std::string profile_nick_;
    bool move_to_member_ = false;
    std::shared_ptr<ClassicHistoryFile> history_file_;
    bool main_toolbar_ = true, gesture_toolbar_ = true, status_bar_ = true;
    int transcript_font_ = 1;
    struct TranscriptState {
        bool focused = false;
        int first = -1; // -1 follows the newest message.
        uint64_t anchor = 0;
        int anchor_line = 0;
        float wheel = 0;
        int grab = -1;
    } transcript_;
    char member_filter_[64]{};
    std::string member_choice_;
    char room_name_[128]{};
    bool room_refocus_ = false;
    struct Visits {
        std::string context;
        std::vector<std::string> destinations;
        int current = -1, pending = -1;
        void observe(const std::string& scope, const std::string& destination);
    } visits_;
    bool composer_active_ = false;
    unsigned composer_revision_ = 0;
    bool private_chat_ = false;
    std::string private_room_;
    std::string preview_name_;
    double preview_start_ = 0;
    bool initialized_ = false;
    bool headless_ = false;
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
