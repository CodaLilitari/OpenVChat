// OpenVChat SDL3 Client — the modern window, and the dialogs it shares with the classic one.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "ui_imgui.hpp"

#include "classic_art.hpp"
#include "emoji.hpp"
#include "fonts.hpp"
#include "web_text.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#endif

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

void copy_str(char* dst, size_t cap, const std::string& src) {
    if (cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

#ifdef OPENVCHAT_HAS_IMGUI
constexpr float kFontSize = 16.0f;

// A button next to the last one, or below it where there is no room.
bool next_button(const char* label) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f) {
        ImGui::NewLine();
    }
    return ImGui::Button(label);
}

// What is copied out of the window has to make sense in other programs.
void copy_real_text(ImGuiContext*, const char* text) {
#ifdef __EMSCRIPTEN__
    web_text::copy(emoji::unpacked(text));
#else
    SDL_SetClipboardText(emoji::unpacked(text).c_str());
#endif
}
#endif

} // namespace

ClientUi::~ClientUi() {
    shutdown();
}

void ClientUi::init(bool headless, const std::string& settings_folder) {
    headless_ = headless;
    if (headless_) return;
#ifdef OPENVCHAT_HAS_IMGUI
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    std::error_code ec;
    fs::create_directories(settings_folder, ec);
    layout_file_ = (fs::path(settings_folder) / "windows.ini").string();
    io.IniFilename = layout_file_.c_str();
    fonts::load();
    on_wine_ = running_on_wine();
    initialized_ = true;
#else
    (void)settings_folder;
#endif
}

void ClientUi::shutdown() {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) {
        clear_classic_art();
        ImGui::DestroyContext();
        initialized_ = false;
    }
#endif
}

bool ClientUi::uses_key(SDL_Scancode key) const {
#ifdef OPENVCHAT_HAS_IMGUI
    if (!initialized_) return false;
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || rebinding_slot_ >= 0 || ImGui::IsAnyItemActive() ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return true;
    // There the arrows walk, whatever was clicked last.
    if (classic_style_) return transcript_.focused || classic_dialog_active_;
    switch (key) {
        case SDL_SCANCODE_RETURN: case SDL_SCANCODE_KP_ENTER: case SDL_SCANCODE_SPACE:
            return io.NavVisible;           // they press what is marked
        case SDL_SCANCODE_UP: case SDL_SCANCODE_DOWN: case SDL_SCANCODE_LEFT: case SDL_SCANCODE_RIGHT:
        case SDL_SCANCODE_PAGEUP: case SDL_SCANCODE_PAGEDOWN: case SDL_SCANCODE_HOME: case SDL_SCANCODE_END:
        case SDL_SCANCODE_TAB: case SDL_SCANCODE_ESCAPE:
            return io.WantCaptureKeyboard;  // they move about in the panel that was clicked last
        default:
            break;
    }
#else
    (void)key;
#endif
    return false;
}

bool ClientUi::wants_mouse() const {
#ifdef OPENVCHAT_HAS_IMGUI
    // A menu opened with the keyboard has the mouse only in the next frame, but a click beside it is still
    // meant to close it, not for the world behind it.
    if (initialized_) return ImGui::GetIO().WantCaptureMouse || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
#endif
    return false;
}

void ClientUi::resync_paths(const ClientConfig& cfg) {
    clear_classic_art();                    // the original's program may be there now, in the same folder
    copy_str(vchat_root_buf_, sizeof(vchat_root_buf_), cfg.vchat_root);
    copy_str(hd_pack_buf_, sizeof(hd_pack_buf_), cfg.hd_pack_dir);
}

#ifdef OPENVCHAT_HAS_IMGUI
void ClientUi::update_lines(const std::vector<ClientEvent>& chat_log) {
    const uint64_t last = lines_.empty() ? 0 : lines_.back().seq;
    for (const auto& ev : chat_log) {
        if (!lines_.empty() && ev.seq <= last) continue;
        Line line;
        line.seq = ev.seq;
        line.words = ev.text;
        const std::string when = "[" + ev.time_str + "] ";
        if (ev.kind == "said") {
            line.text = when + "<" + ev.who + "> " + ev.text;
        } else if (ev.kind == "whisper") {
            line.text = when + "(whisper from " + ev.who + ") " + ev.text;
            line.colour = {1.0f, 0.7f, 0.9f, 1.0f};
        } else if (ev.kind == "whispered") {
            line.text = when + "(whisper to " + ev.to + ") " + ev.text;
            line.colour = {0.9f, 0.7f, 1.0f, 1.0f};
        } else if (ev.kind == "gesture") {
            line.text = when + "* " + ev.who + " " + ev.gesture;
            line.colour = {0.5f, 1.0f, 0.7f, 1.0f};
        } else if (ev.kind == "action") {
            line.text = when + "* " + ev.who + " " + ev.text;
            line.colour = {0.7f, 0.9f, 1.0f, 1.0f};
        } else {
            line.text = when + "[" + ev.kind + "] " + ev.who + " " + (ev.text.empty() ? ev.channel : ev.text);
            line.quiet = true;
        }
        if (line.words.empty()) line.words = line.text;
        line.text = shown(line.text);
        lines_.push_back(std::move(line));
    }
    while (lines_.size() > chat_log.size()) lines_.pop_front();
}

void ClientUi::apply_style(const ClientConfig& cfg, float scale) {
    const bool classic = cfg.renderer == RendererMode::Classic;
    classic_style_ = classic;
    applied_scale_ = scale;
    applied_high_contrast_ = cfg.accessibility.high_contrast;
    ImGuiStyle st;
    if (applied_high_contrast_ || !classic) {
        ImGui::StyleColorsDark(&st);
    } else {
        ImGui::StyleColorsLight(&st);
        st.Colors[ImGuiCol_WindowBg] = ImVec4(0.94f, 0.94f, 0.94f, 1.0f);
        st.Colors[ImGuiCol_MenuBarBg] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        st.Colors[ImGuiCol_FrameBg] = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
        st.Colors[ImGuiCol_Button] = ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
        st.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.69f, 0.79f, 0.89f, 1.0f);
        st.FrameBorderSize = 1.0f;
        st.ScrollbarRounding = 0.0f;
    }
    if (classic) st.WindowMenuButtonPosition = ImGuiDir_None;       // its dialogs have no triangle to fold them up
    if (applied_high_contrast_) {
        st.Colors[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.96f);
        st.Colors[ImGuiCol_Text] = ImVec4(1.0f, 1.0f, 0.90f, 1.0f);
        st.Colors[ImGuiCol_Border] = ImVec4(1.0f, 0.90f, 0.20f, 1.0f);
        st.FrameBorderSize = 1.5f;
        st.WindowBorderSize = 2.0f;
    }
    const float frame = std::min(st.FrameBorderSize, 1.0f), window = std::min(st.WindowBorderSize, 1.0f);
    st.ScaleAllSizes(scale);
    st.FrameBorderSize = std::max(st.FrameBorderSize, frame);       // it rounds down, to none below 1
    st.WindowBorderSize = std::max(st.WindowBorderSize, window);
    st.FontSizeBase = !classic ? kFontSize : on_wine_ ? 14.0f : 15.0f;
    st.FontScaleMain = scale;
    ImGui::GetStyle() = st;
    ImGuiIO& io = ImGui::GetIO();
    io.FontDefault = fonts::face(classic ? fonts::Face::Classic : fonts::Face::Window);
    io.ConfigNavCaptureKeyboard = !classic;                 // see uses_key
}
#endif

ImDrawData* ClientUi::build_frame(ClientConfig& cfg,
                                  const WorldScene& scene,
                                  const IrcSession& irc,
                                  const char* active_renderer_name,
                                  const std::string& hovered_status,
                                  const std::vector<std::string>& discovered_worlds,
                                  const std::vector<ClientEvent>& chat_log,
                                  const std::vector<AccessibleAnnouncement>& a11y_log,
                                  const AssetSetupUiState& asset_setup,
                                  bool overview_camera,
                                  float display_scale,
                                  const UiCallbacks& cb) {
#ifdef OPENVCHAT_HAS_IMGUI
    if (!initialized_ || headless_) return nullptr;

    // As large as the rest of the computer's windows, times what the user chose. Not while a slider is held,
    // which would move away under the mouse.
    const bool classic = cfg.renderer == RendererMode::Classic;
    float scale = std::clamp(cfg.accessibility.ui_scale, 0.8f, 2.0f) * std::clamp(display_scale, 0.5f, 8.0f);
    if (classic) {                          // whose parts all have their places, so they have to fit in
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        scale = ClassicLayout::measure(static_cast<int>(size.x), static_cast<int>(size.y), scale).scale;
    }
    if (applied_scale_ == 0.0f || classic != classic_style_ || (!ImGui::IsAnyItemActive() &&
            (scale != applied_scale_ || cfg.accessibility.high_contrast != applied_high_contrast_))) {
        apply_style(cfg, scale);
    }

    if (!buffers_synced_) {
        copy_str(server_buf_, sizeof(server_buf_), cfg.server);
        copy_str(nick_buf_, sizeof(nick_buf_), cfg.nick);
        copy_str(channel_buf_, sizeof(channel_buf_), cfg.channel);
        copy_str(avatar_buf_, sizeof(avatar_buf_), cfg.avatar);
        copy_str(vchat_root_buf_, sizeof(vchat_root_buf_), cfg.vchat_root);
        copy_str(hd_pack_buf_, sizeof(hd_pack_buf_), cfg.hd_pack_dir);
        buffers_synced_ = true;
    }
    if (!auto_opened_setup_ && asset_setup.open_on_start) {
        show_asset_setup_ = true;
        auto_opened_setup_ = true;
    }

    fonts::find_missing();
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = copy_real_text;
#ifdef __EMSCRIPTEN__
    web_text::begin();
#endif
    ImGui::NewFrame();
    const ImGuiIO& io = ImGui::GetIO();
    const float px = applied_scale_;        // what was one pixel, on a screen of any density
    const auto next_dialog = [&](float width, float height) {
        if (classic) dialog_size(width, height);
        else ImGui::SetNextWindowSize(ImVec2(width * px, height * px), ImGuiCond_FirstUseEver);
    };

    if (classic) {
        classic_frame(cfg, scene, irc, hovered_status, chat_log, overview_camera, cb);
    } else {
    classic_viewport_ = {};
    classic_dialog_active_ = transcript_.focused = false;

    // Top menu bar
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("World")) {
            if (ImGui::MenuItem("Worlds Browser...", nullptr, show_worlds_)) show_worlds_ = !show_worlds_;
            if (ImGui::MenuItem("Import / Locate V-Chat Files...", nullptr, show_asset_setup_)) {
                show_asset_setup_ = !show_asset_setup_;
                if (show_asset_setup_ && cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(overview_camera ? "Switch to Avatar Camera" : "Switch to Overview Camera", "Tab")) {
                if (cb.on_toggle_camera) cb.on_toggle_camera();
            }
            if (ImGui::MenuItem("Go to Entry Point", nullptr, false, scene.loaded()) && cb.on_go_to_entry) cb.on_go_to_entry();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Avatar")) {
            if (ImGui::MenuItem("Select Avatar...")) show_avatar_ = true;
#ifndef __EMSCRIPTEN__
            if (ImGui::MenuItem("Install Custom Avatar...")) offer_custom_avatar(nullptr);
#endif
            if (ImGui::MenuItem("Change Nickname...")) ask_nickname(cfg, irc);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Network")) {
            if (ImGui::MenuItem("Connect / Channel...", nullptr, show_connect_)) show_connect_ = !show_connect_;
            if (ImGui::MenuItem("Message of the Day...", nullptr, false, irc.is_connected())) show_motd_ = true;
            if (irc.phase() != IrcSession::Phase::Offline && ImGui::MenuItem("Disconnect")) {
                if (cb.on_disconnect) cb.on_disconnect();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Renderer")) {
            if (ImGui::MenuItem("Classic (V-Chat palette / nearest)", "F2", cfg.renderer == RendererMode::Classic)) {
                if (cb.on_switch_renderer) cb.on_switch_renderer(RendererMode::Classic);
            }
            if (ImGui::MenuItem("Modern (SDL3 GPU / MSAA / HD packs)", "F2", cfg.renderer == RendererMode::Modern)) {
                if (cb.on_switch_renderer) cb.on_switch_renderer(RendererMode::Modern);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Settings & Controls...", nullptr, show_settings_)) show_settings_ = !show_settings_;
            ImGui::EndMenu();
        }
        ImGui::Separator();
        ImGui::Text("World: %s | %s | %s",
                    scene.loaded() ? shown(scene.name()).c_str() : "(none)",
                    active_renderer_name ? active_renderer_name : "?",
                    irc.is_joined() ? shown(irc.channel()).c_str() : irc.is_connected() ? "connected"
                        : irc.phase() == IrcSession::Phase::Connecting ? "connecting..." : "offline");
        ImGui::EndMainMenuBar();
    }

    // Gesture bar (top-left)
    ImGui::SetNextWindowPos(ImVec2(10 * px, 30 * px), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.75f);
    if (ImGui::Begin("Gestures", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoCollapse)) {
        const char* names[] = {"Wave", "Happy", "Flirt", "Shrug", "Sad", "Angry", "Silly"};
        for (int i = 0; i < 7; ++i) {
            if (i > 0) ImGui::SameLine();
            if (ImGui::Button(names[i])) {
                if (cb.on_gesture) cb.on_gesture(names[i]);
            }
        }
    }
    ImGui::End();

    // Right sidebar: Members & Portals / Hotlinks
    ImGui::SetNextWindowPos(ImVec2(std::max(10.0f * px, io.DisplaySize.x - 290.0f * px), 30 * px), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(280 * px, 360 * px), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Room & Portals")) {
        if (ImGui::BeginTabBar("RoomTabs")) {
            if (ImGui::BeginTabItem("Members")) {
                const auto members = irc.members();
                ImGui::Text("You: %s (%s)", shown(irc.nick()).c_str(), shown(irc.avatar_file()).c_str());
                ImGui::Separator();
                for (const auto& m : members) {
                    ImGui::PushID(m.nick.c_str());
                    if (ImGui::Selectable(shown(m.nick).c_str(), whisper_target_ == m.nick)) whisper_target_ = m.nick;
                    if (m.ignored) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("(ignored)");
                    }
                    if (m.uses_vchat) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("[%s]", m.avatar_file.empty() ? "vchat" : shown(m.avatar_file).c_str());
                    }
                    if (!m.last_gesture.empty()) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "(%s)", m.last_gesture.c_str());
                    }
                    ImGui::PopID();
                }
                if (!whisper_target_.empty()) {
                    ImGui::Separator();
                    for (const auto& m : members) {
                        bool ignored = m.ignored;
                        if (m.nick == whisper_target_ && ImGui::Checkbox("Ignore what they say", &ignored) &&
                            cb.on_set_ignored) cb.on_set_ignored(m.nick, ignored);
                    }
                    ImGui::Text("Whisper to %s:", shown(whisper_target_).c_str());
                    const bool enter = whisper_input_.draw("##whisper", "", 88.0f * px);
                    ImGui::SameLine();
                    if (whisper_emoji_.draw("whisper", whisper_input_, cfg) && cb.on_save_settings) cb.on_save_settings();
                    ImGui::SameLine();
                    if ((ImGui::Button("Send") || enter) && !whisper_input_.empty()) {
                        const std::string words = whisper_input_.take();
                        if (cb.on_send_whisper) cb.on_send_whisper(whisper_target_, words);
                    }
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Portals & Links")) {
                const auto& links = scene.hotlinks();
                if (links.empty()) {
                    ImGui::TextDisabled("No hotlinks in this world.");
                }
                for (size_t i = 0; i < links.size(); ++i) {
                    const auto& l = links[i];
                    ImGui::PushID(static_cast<int>(i));
                    std::string label = "[" + l.kind + "] " + l.object;
                    if (!l.description.empty()) label += " - " + l.description;
                    if (ImGui::Button(shown(label).c_str(), ImVec2(-1, 0))) {
                        if (cb.on_activate_hotlink) cb.on_activate_hotlink(static_cast<int>(i));
                    }
                    ImGui::PopID();
                }
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();

    // Bottom chat panel + status bar
    ImGui::SetNextWindowPos(ImVec2(10 * px, std::max(80.0f * px, io.DisplaySize.y - 220.0f * px)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(std::min(760.0f * px, io.DisplaySize.x - 20.0f * px), 190 * px), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Chat")) {
        update_lines(chat_log);
        ImGui::BeginChild("ChatScroll", ImVec2(0, -32 * px), true);
        for (const auto& line : lines_) {
            ImGui::PushID(static_cast<int>(line.seq));
            ImGui::PushStyleColor(ImGuiCol_Text, line.quiet ? ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)
                                  : line.colour[3] > 0.0f
                                      ? ImVec4(line.colour[0], line.colour[1], line.colour[2], line.colour[3])
                                      : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::TextWrapped("%s", line.text.c_str());
            ImGui::PopStyleColor();
            if (ImGui::BeginPopupContextItem("line")) {
                if (ImGui::MenuItem("Copy")) ImGui::SetClipboardText(line.words.c_str());
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        if (focus_chat_) {
            focus_chat_ = false;
            chat_input_.focus();
        }
        const bool enter = chat_input_.draw("##chat_input", "", 102.0f * px);
        ImGui::SameLine();
        if (chat_emoji_.draw("chat", chat_input_, cfg) && cb.on_save_settings) cb.on_save_settings();
        ImGui::SameLine();
        if ((ImGui::Button("Say", ImVec2(60 * px, 0)) || enter) && !chat_input_.empty()) {
            const std::string words = chat_input_.take();
            if (cb.on_send_chat) cb.on_send_chat(words);
        }
    }
    ImGui::End();

    // Status bar (bottom strip) for hovered hotlinks/portals
    if (!hovered_status.empty()) {
        ImGui::SetNextWindowPos(ImVec2(10 * px, io.DisplaySize.y - 28 * px));
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("##Status", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::Text("%s", shown(hovered_status).c_str());
        ImGui::End();
    }
    }   // the modern window's panels

    // Optional Worlds Browser
    if (show_worlds_) {
        next_dialog(320, 400);
        if (ImGui::Begin("Worlds Browser", &show_worlds_)) {
            dialog_focus(show_worlds_);
            if (discovered_worlds.empty()) {
                ImGui::TextWrapped("No worlds found. Import or locate your V-Chat 2.0 files first.");
                if (ImGui::Button("Import / Locate V-Chat Files...")) {
                    show_asset_setup_ = true;
                    if (cb.on_rescan_vchat) cb.on_rescan_vchat();
                }
            }
            for (const auto& wp : discovered_worlds) {
                const std::string wname = fs::path(wp).filename().string();
                ImGui::PushID(wp.c_str());                  // two folders may have a world of the same name
                if (ImGui::Button(shown(wname).c_str(), ImVec2(-1, 0))) {
                    if (cb.on_open_world) cb.on_open_world(wp);
                    if (classic) show_worlds_ = false;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

    // Optional Connect dialog
    if (connect_asked_ && irc.phase() != IrcSession::Phase::Connecting) {
        connect_asked_ = false;             // it stays open for another try, or a certificate to trust
        if (irc.is_connected()) show_connect_ = false;
    }
    if (show_connect_) {
        next_dialog(440, 330);
        if (ImGui::Begin("Connect to IRC", &show_connect_)) {
            dialog_focus(show_connect_);
            if (classic && ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::InputText("Server", server_buf_, sizeof(server_buf_));
            ImGui::InputInt("Port", &cfg.port);
            if (ImGui::Checkbox("TLS (port 6697)", &cfg.tls)) {
                if (cfg.tls && cfg.port == 6667) cfg.port = 6697;
                if (!cfg.tls && cfg.port == 6697) cfg.port = 6667;
            }
            ImGui::InputText("Nick", nick_buf_, sizeof(nick_buf_));
            ImGui::InputText("Channel", channel_buf_, sizeof(channel_buf_));
            ImGui::InputText("Avatar", avatar_buf_, sizeof(avatar_buf_));
            struct Alphabet { int code_page; const char* name; };
            static constexpr Alphabet kAlphabets[] = {
                {0, "Western or Cyrillic"}, {1250, "Central European"}, {1251, "Cyrillic"}, {1252, "Western"},
                {1253, "Greek"}, {1254, "Turkish"}, {1255, "Hebrew"}, {1256, "Arabic"}, {1257, "Baltic"},
                {1258, "Vietnamese"}, {874, "Thai"}};
            const char* alphabet = kAlphabets[0].name;
            for (const auto& a : kAlphabets) alphabet = a.code_page == cfg.code_page ? a.name : alphabet;
            if (ImGui::BeginCombo("Old letters", alphabet)) {
                for (const auto& a : kAlphabets) {
                    if (ImGui::Selectable(a.name, a.code_page == cfg.code_page)) cfg.code_page = a.code_page;
                }
                ImGui::EndCombo();
            }
            ImGui::SetItemTooltip("What people on the original V-Chat write in. It knows only\nthe alphabet of its Windows. Everyone else reads every letter.");
            bool only_old = !cfg.utf8_chat;
            if (ImGui::Checkbox("Everyone here uses the original V-Chat", &only_old)) cfg.utf8_chat = !only_old;
            ImGui::SetItemTooltip("Sends nothing it cannot show: emoji become :) and :black_heart:");
            const bool connecting = irc.phase() == IrcSession::Phase::Connecting;
            ImGui::BeginDisabled(connecting);
            if (ImGui::Button("Connect & Join")) {
                cfg.server = server_buf_;
                cfg.nick = nick_buf_;
                cfg.channel = channel_buf_;
                cfg.avatar = avatar_buf_;
                if (cb.on_connect) cb.on_connect();
                copy_str(nick_buf_, sizeof(nick_buf_), irc.nick());     // a guest name, if it was empty
                connect_asked_ = true;
            }
            ImGui::EndDisabled();
            if (connecting) {
                ImGui::SameLine();
                if (ImGui::Button("Cancel") && cb.on_disconnect) cb.on_disconnect();
            } else if (irc.is_connected()) {
                ImGui::SameLine();
                if (ImGui::Button("Join Channel")) {
                    cfg.channel = channel_buf_;
                    if (cb.on_join_channel) cb.on_join_channel(cfg.channel);
                }
            }
            if (connecting) {
                ImGui::TextDisabled("Connecting to %s...", irc.server().c_str());
            } else if (irc.phase() == IrcSession::Phase::Offline && !irc.last_error().empty()) {
                ImGui::TextWrapped("Not connected: %s.", shown(irc.last_error()).c_str());
                if (!irc.untrusted_certificate().empty()) {
                    ImGui::TextWrapped("Trust it only if that is what the server's owner says it should be.");
                    if (ImGui::Button("Trust this certificate from now on") && cb.on_trust_certificate) {
                        cb.on_trust_certificate();
                        connect_asked_ = true;
                    }
                }
            }
        }
        ImGui::End();
    }

    // Optional Settings & Rebindable Controls dialog
    if (show_settings_) {
        next_dialog(500, 460);
        if (ImGui::Begin("Settings & Rebindable Controls", &show_settings_)) {
            dialog_focus(show_settings_);
            const auto& st = ImGui::GetStyle();
            const float beside = ImGui::CalcTextSize("HD Pack Folder").x + ImGui::CalcTextSize("Browse...").x +
                                 st.ItemInnerSpacing.x + st.ItemSpacing.x + st.FramePadding.x * 2.0f + 2.0f;
            ImGui::SetNextItemWidth(-beside);
            ImGui::InputText("V-Chat Folder", vchat_root_buf_, sizeof(vchat_root_buf_));
            ImGui::SameLine();
            if (ImGui::Button("Browse...##vchat") && cb.on_browse_vchat_folder) {
                cb.on_browse_vchat_folder();
            }
            ImGui::SetNextItemWidth(-beside);
            ImGui::InputText("HD Pack Folder", hd_pack_buf_, sizeof(hd_pack_buf_));
            ImGui::SameLine();
            if (ImGui::Button("Browse...##hdpack") && cb.on_browse_hd_pack_folder) {
                cb.on_browse_hd_pack_folder();
            }
            if (ImGui::Button("Apply & Save Folders")) {
                cfg.vchat_root = vchat_root_buf_;
                cfg.hd_pack_dir = hd_pack_buf_;
                if (cb.on_options_changed) cb.on_options_changed();
            }
            ImGui::SameLine();
            if (ImGui::Button("V-Chat Files Setup Wizard...")) {
                show_asset_setup_ = true;
                if (cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::Separator();
            if (ImGui::Checkbox("Classic: world.pal quantization", &cfg.classic_palette)) {
                if (cb.on_options_changed) cb.on_options_changed();
            }
            const char* msaa_items[] = {"Off (1x)", "2x MSAA", "4x MSAA"};
            int msaa_idx = (cfg.msaa_samples >= 4) ? 2 : (cfg.msaa_samples >= 2 ? 1 : 0);
            if (ImGui::Combo("Modern: MSAA", &msaa_idx, msaa_items, 3)) {
                cfg.msaa_samples = (msaa_idx == 2) ? 4 : (msaa_idx == 1 ? 2 : 1);
                if (cb.on_options_changed) cb.on_options_changed();
            }
            bool changed = ImGui::SliderFloat("Audio Volume", &cfg.master_volume, 0.0f, 1.0f);
            changed |= ImGui::Checkbox("Mute Audio", &cfg.muted);

            ImGui::Separator();
            ImGui::Text("Accessibility (%s):", AccessibilityManager::tts_backend_name());
            changed |= ImGui::Checkbox("Text-to-Speech (TTS)", &cfg.accessibility.tts_enabled);
            changed |= ImGui::Checkbox("Announce gestures in text/TTS", &cfg.accessibility.announce_gestures);
            changed |= ImGui::Checkbox("Announce arrivals/departures", &cfg.accessibility.announce_arrivals);
            changed |= ImGui::Checkbox("High-contrast UI theme", &cfg.accessibility.high_contrast);
            changed |= ImGui::SliderFloat("UI Scale", &cfg.accessibility.ui_scale, 0.9f, 2.0f, "%.2fx");
            if (changed && cb.on_options_changed) cb.on_options_changed();
            ImGui::Checkbox("Show Accessible Transcript Window", &show_a11y_log_);

            ImGui::Separator();
            ImGui::Text("Key Bindings (click to rebind):");
            struct BindRow { const char* label; SDL_Scancode* key; };
            BindRow rows[] = {
                {"Move Forward", &cfg.keys.move_forward},
                {"Move Backward", &cfg.keys.move_backward},
                {"Turn Left", &cfg.keys.turn_left},
                {"Turn Right", &cfg.keys.turn_right},
                {"Strafe Left", &cfg.keys.strafe_left},
                {"Strafe Right", &cfg.keys.strafe_right},
                {"Fly Up", &cfg.keys.move_up},
                {"Fly Down", &cfg.keys.move_down},
                {"Toggle Camera", &cfg.keys.toggle_camera},
                {"Toggle Renderer", &cfg.keys.toggle_renderer},
            };
            if (rebinding_slot_ >= 0) {
                int num_keys = 0;
                const bool* kstate = SDL_GetKeyboardState(&num_keys);
                for (int sc = 4; sc < num_keys; ++sc) {
                    if (kstate[sc]) {
                        *rows[rebinding_slot_].key = static_cast<SDL_Scancode>(sc);
                        rebinding_slot_ = -1;
                        break;
                    }
                }
            }
            for (int i = 0; i < static_cast<int>(sizeof(rows) / sizeof(rows[0])); ++i) {
                ImGui::PushID(i);
                const char* kname = (rebinding_slot_ == i) ? "<Press key...>" : SDL_GetScancodeName(*rows[i].key);
                ImGui::Text("%-16s", rows[i].label);
                ImGui::SameLine(180 * px);
                if (ImGui::Button(kname, ImVec2(140 * px, 0))) {
                    rebinding_slot_ = i;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
        if (!show_settings_) rebinding_slot_ = -1;
    }

    // V-Chat 2.0 Files Setup Wizard (shared with vchatfmt, MCP tools, and Blender add-on)
    if (show_asset_setup_) {
        next_dialog(760, 520);
        if (ImGui::Begin("V-Chat 2.0 Files Setup", &show_asset_setup_)) {
            dialog_focus(show_asset_setup_);
            ImGui::TextWrapped(
                "OpenVChat ships none of Microsoft's files. Point OpenVChat at your existing "
                "Microsoft V-Chat 2.0 installation or import a downloaded archive (.zip / .exe / .cab). "
                "The saved folder is shared automatically with openvchat-client, vchatfmt, the MCP "
                "agent server, and the Blender world add-on.");
            if (!asset_setup.demo_world.empty()) {
                if (ImGui::Button("Visit Moon Hall") && cb.on_open_world) {
                    cb.on_open_world(asset_setup.demo_world);
                    show_asset_setup_ = false;
                }
                ImGui::SameLine();
                ImGui::TextDisabled("a room of our own, if you have no V-Chat files yet");
            }
            ImGui::Separator();

            ImGui::Text("1. Download Original V-Chat 2.0 Files (opens in your web browser):");
            if (ImGui::Button("MS V-Chat Museum (Suite)")) {
                if (cb.on_open_url) cb.on_open_url("https://msvchat.github.io/");
            }
            if (next_button("archive.org (2.0.0.220 vchat2L.exe)")) {
                if (cb.on_open_url) cb.on_open_url("https://archive.org/details/2.0.0.220-vchat-2-l");
            }
            if (next_button("archive.org (Worlds ZIP)")) {
                if (cb.on_open_url) cb.on_open_url("https://archive.org/details/vchatreleasesworlds");
            }

            ImGui::Separator();
            ImGui::Text("2. Locate or Import Into OpenVChat:");
            if (asset_setup.busy) {
                ImGui::BeginDisabled();
            }
            if (ImGui::Button("Auto-Detect Installed V-Chat")) {
                if (cb.on_autodetect_vchat) cb.on_autodetect_vchat();
            }
            if (next_button("Browse V-Chat Folder...")) {
                if (cb.on_browse_vchat_folder) cb.on_browse_vchat_folder();
            }
            if (next_button("Import Installer / Archive (.zip / .exe / .cab)...")) {
                if (cb.on_import_vchat_archive) cb.on_import_vchat_archive();
            }
            if (asset_setup.busy) {
                ImGui::EndDisabled();
                ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "Importing archive... please wait.");
            }

            if (!asset_setup.status_message.empty()) {
                ImGui::TextWrapped("%s", shown(asset_setup.status_message).c_str());
            }
            if (asset_setup.needs_inno_launcher && !asset_setup.installer_to_launch.empty()) {
                if (ImGui::Button("Run Downloaded Installer Normally")) {
                    if (cb.on_launch_inno_installer) cb.on_launch_inno_installer(asset_setup.installer_to_launch);
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(Then click Auto-Detect Installed V-Chat)");
            }

            ImGui::Separator();
            const auto& inv = asset_setup.inventory;
            ImGui::Text("Active Folder: %s", cfg.vchat_root.empty() ? "(not set)" : shown(cfg.vchat_root).c_str());
            ImGui::Text("Worlds: %d  |  Avatars: %d  |  GIF Textures: %d  |  WAV Sounds: %d  |  Verified Binaries: %d/8",
                        inv.world_count, inv.avatar_count, inv.texture_count, inv.sound_count, inv.verified_binaries);

            if (ImGui::BeginTable("BinariesTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("Binary", ImGuiTableColumnFlags_WidthFixed, 115.0f * px);
                ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 85.0f * px);
                ImGui::TableSetupColumn("Verified Build / Path", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableHeadersRow();
                for (const auto& b : inv.binaries) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextUnformatted(b.name.c_str());
                    ImGui::TableSetColumnIndex(1);
                    if (b.status == "verified") {
                        ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.45f, 1.0f), "VERIFIED");
                    } else if (b.status == "unknown") {
                        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.30f, 1.0f), "UNKNOWN");
                    } else {
                        ImGui::TextDisabled("missing");
                    }
                    ImGui::TableSetColumnIndex(2);
                    if (b.status == "verified") {
                        ImGui::TextUnformatted(b.verified_label.c_str());
                    } else if (b.status == "unknown") {
                        ImGui::Text("%s...", b.sha256.substr(0, 16).c_str());
                    } else {
                        ImGui::TextDisabled("-");
                    }
                }
                ImGui::EndTable();
            }
            if (ImGui::Button("Re-Scan")) {
                if (cb.on_rescan_vchat) cb.on_rescan_vchat();
            }
            ImGui::SameLine();
            ImGui::TextDisabled("Shared config: %s",
                                shown(cfg.config_path.empty() ? default_config_path() : cfg.config_path).c_str());
        }
        ImGui::End();
    }

    if (show_a11y_log_) {
        next_dialog(420, 260);
        if (ImGui::Begin("Accessible Transcript", &show_a11y_log_)) {
            dialog_focus(show_a11y_log_);
            for (const auto& a : a11y_log) {
                ImGui::TextWrapped("[%s] %s", a.category.c_str(), shown(a.text).c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::End();
    }

    shared_dialogs(cfg, scene, irc, cb);

    ImGui::Render();
#ifdef __EMSCRIPTEN__
    web_text::follow();
#endif
    return ImGui::GetDrawData();
#else
    (void)cfg; (void)scene; (void)irc; (void)active_renderer_name; (void)hovered_status;
    (void)discovered_worlds; (void)chat_log; (void)a11y_log; (void)asset_setup;
    (void)overview_camera; (void)display_scale; (void)cb;
    return nullptr;
#endif
}

} // namespace openvchat
