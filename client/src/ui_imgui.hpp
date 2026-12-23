// OpenVChat SDL3 Client — the two windows: panels over the world (modern), and one that looks and works like
// the original V-Chat 2.0's (classic, in ui_classic.cpp). They share their dialogs.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "accessibility.hpp"
#include "classic_layout.hpp"
#include "config.hpp"
#include "irc_session.hpp"
#include "originals_setup.hpp"
#include "scene.hpp"
#include "ui_emoji.hpp"

#include <array>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct ImDrawData;

namespace openvchat {

struct AvatarChooser;
struct ClassicHistoryFile;
struct ClassicLines;
struct CustomAvatarDialog;

struct AssetSetupUiState {
    bool open_on_start = false;
    bool busy = false;
    bool needs_inno_launcher = false;
    std::string installer_to_launch;
    std::string status_message;
    std::string demo_world;             // a world that came with this program, if one did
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
    std::function<void()> on_save_settings;             // only write them down
    std::function<void()> on_toggle_camera;
    std::function<void()> on_go_to_entry;
    std::function<void(const RemoteMember& member)> on_find_member;     // walk up to them
    std::function<void(const std::string& nick, bool ignored)> on_set_ignored;
    std::function<void()> on_clear_history;
    std::function<void(const std::string& problem)> on_problem;         // to show in the chat
    std::function<void()> on_exit;
    std::function<void*()> portrait;                    // our avatar's sheet, as a texture
    std::function<void(const std::string& avatar_file)> on_set_avatar;
    std::function<void(const std::string& avatar_file)> on_avatar_files_changed;
    std::function<bool()> on_request_motd;
    std::function<bool(const std::string& nick)> on_change_nick;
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

    // Is this key for the panels, and not for the world behind them? All are while someone types.
    bool uses_key(SDL_Scancode key) const;
    bool wants_mouse() const;
    // Where the classic window shows the world, in the window's own units. Nowhere in the modern one, which
    // has it behind everything.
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
                            float display_scale,        // 1.0 on an ordinary screen, 3.0 at 300 %
                            const UiCallbacks& cb);

    void resync_paths(const ClientConfig& cfg);
    void open_asset_setup() { show_asset_setup_ = true; }
    void focus_chat() { focus_chat_ = true; }
    void preview_gesture(const std::string& name);      // on our picture in the classic window
    void offer_custom_avatar(const char* path);         // a dialog to install it from there; nullptr: from anywhere

private:
#ifdef OPENVCHAT_HAS_IMGUI
    // The chat as it is shown, kept so that emoji and broken letters are looked for only once.
    struct Line {
        uint64_t seq = 0;
        std::string text;
        std::string words;                              // for copying
        std::array<float, 4> colour{};                  // none: the usual one
        bool quiet = false;
    };
    void update_lines(const std::vector<ClientEvent>& chat_log);
    void apply_style(const ClientConfig& cfg, float scale);

    void classic_frame(ClientConfig&, const WorldScene&, const IrcSession&, const std::string& hovered,
                       const std::vector<ClientEvent>&, bool overview, const UiCallbacks&);
    void classic_transcript(const ClassicLayout&, const std::vector<ClientEvent>&, bool connected, bool in_world,
                            bool shortcuts, bool high_contrast);

    // The dialogs of ui_classic.cpp that both windows have.
    void shared_dialogs(ClientConfig&, const WorldScene&, const IrcSession&, const UiCallbacks&);
    void select_avatar_dialog(ClientConfig&, const WorldScene&, const UiCallbacks&);
    void custom_avatar_dialog(ClientConfig&, const WorldScene&, const UiCallbacks&);
    void motd_dialog(const IrcSession&, const UiCallbacks&);
    void nickname_dialog(ClientConfig&, const IrcSession&, const UiCallbacks&);
    void ask_nickname(const ClientConfig&, const IrcSession&);
    // After its Begin(): Escape closes the dialog in the classic window, and it has the keyboard to itself.
    void dialog_focus(bool& visible);
    void dialog_size(float width, float height);        // at scale 1; in the middle

    std::deque<Line> lines_;
    EmojiField chat_input_;
    EmojiField whisper_input_;
    EmojiPicker chat_emoji_;
    EmojiPicker whisper_emoji_;
#endif
    bool initialized_ = false;
    bool headless_ = false;
    std::string layout_file_;               // where the windows are; ImGui keeps only a pointer to it
    std::string whisper_target_;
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
    bool connect_asked_ = false;                        // the dialog closes once we are in
    bool show_a11y_log_ = false;
    bool show_asset_setup_ = false;
    bool auto_opened_setup_ = false;
    bool applied_high_contrast_ = false;
    float applied_scale_ = 0.0f;
    bool focus_chat_ = false;
    int rebinding_slot_ = -1;

    bool show_avatar_ = false;
    bool show_motd_ = false, motd_request_failed_ = false;
    bool show_nickname_ = false, nickname_online_ = false, nickname_failed_ = false;
    char nickname_[64]{};
    std::shared_ptr<AvatarChooser> chooser_;
    std::shared_ptr<CustomAvatarDialog> custom_avatar_;
    std::string preview_name_;                          // the gesture on our picture
    double preview_start_ = 0;

    // The classic window's own.
    Pane classic_viewport_{};
    bool classic_style_ = false;
    bool classic_dialog_active_ = false;
    bool on_wine_ = false;                              // where the original's window is a little smaller
    float divider_grab_ = 0;
    bool show_help_ = false, show_about_ = false, show_properties_ = false, show_profile_ = false;
    bool show_enter_room_ = false, show_room_list_ = false, show_find_member_ = false;
    bool show_spectators_ = true;
    bool main_toolbar_ = true, gesture_toolbar_ = true, status_bar_ = true;
    int help_target_ = -1;
    int transcript_font_ = 1;
    std::string profile_nick_;
    std::shared_ptr<ClassicHistoryFile> history_file_;
    std::shared_ptr<ClassicLines> classic_lines_;
    struct TranscriptState {
        bool focused = false;
        int first = -1;                                 // the row at the top; -1 follows the newest message
        uint64_t anchor = 0;
        int anchor_line = 0;
        float wheel = 0;
        int grab = -1;
    } transcript_;
    char member_filter_[64]{};
    std::string member_choice_;
    bool move_to_member_ = false;
    char room_name_[128]{}, room_key_[64]{};
    bool room_refocus_ = false;
    // Where we were, for Go Back and Go Forward: worlds, or a server's channels.
    struct Visits {
        std::string context;
        std::vector<std::string> destinations;
        int current = -1, pending = -1;
        void observe(const std::string& scope, const std::string& destination, bool on_the_way);
    } visits_;
    bool private_chat_ = false;                         // the message box whispers
    std::string private_room_;
};

} // namespace openvchat
