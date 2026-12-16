// OpenVChat SDL3 Client — Dear ImGui UI implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "ui_imgui.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#endif

#include <SDL3/SDL_keyboard.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

void copy_str(char* dst, size_t cap, const std::string& src) {
    if (cap == 0) return;
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

} // namespace

ClientUi::~ClientUi() {
    shutdown();
}

void ClientUi::init(bool headless) {
    headless_ = headless;
    if (headless_) return;
#ifdef OPENVCHAT_HAS_IMGUI
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    initialized_ = true;
#endif
}

void ClientUi::shutdown() {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) {
        ImGui::DestroyContext();
        initialized_ = false;
    }
#endif
}

bool ClientUi::wants_keyboard() const {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) return ImGui::GetIO().WantCaptureKeyboard;
#endif
    return false;
}

bool ClientUi::wants_mouse() const {
#ifdef OPENVCHAT_HAS_IMGUI
    if (initialized_) return ImGui::GetIO().WantCaptureMouse;
#endif
    return false;
}

ImDrawData* ClientUi::build_frame(ClientConfig& cfg,
                                  const WorldScene& scene,
                                  const IrcSession& irc,
                                  const char* active_renderer_name,
                                  const std::string& hovered_status,
                                  const std::vector<std::string>& discovered_worlds,
                                  const std::vector<ClientEvent>& chat_log,
                                  const std::vector<AccessibleAnnouncement>& a11y_log,
                                  bool overview_camera,
                                  const UiCallbacks& cb) {
#ifdef OPENVCHAT_HAS_IMGUI
    if (!initialized_ || headless_) return nullptr;

    if (cfg.accessibility.high_contrast != applied_high_contrast_) {
        applied_high_contrast_ = cfg.accessibility.high_contrast;
        if (applied_high_contrast_) {
            ImGui::StyleColorsDark();
            ImGuiStyle& st = ImGui::GetStyle();
            st.Colors[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 0.96f);
            st.Colors[ImGuiCol_Text] = ImVec4(1.0f, 1.0f, 0.90f, 1.0f);
            st.Colors[ImGuiCol_Border] = ImVec4(1.0f, 0.90f, 0.20f, 1.0f);
            st.FrameBorderSize = 1.5f;
            st.WindowBorderSize = 2.0f;
        } else {
            ImGui::StyleColorsDark();
        }
    }
    ImGui::GetIO().FontGlobalScale = std::clamp(cfg.accessibility.ui_scale, 0.8f, 2.0f);

    if (!buffers_synced_) {
        copy_str(server_buf_, sizeof(server_buf_), cfg.server);
        copy_str(nick_buf_, sizeof(nick_buf_), cfg.nick);
        copy_str(channel_buf_, sizeof(channel_buf_), cfg.channel);
        copy_str(avatar_buf_, sizeof(avatar_buf_), cfg.avatar);
        copy_str(vchat_root_buf_, sizeof(vchat_root_buf_), cfg.vchat_root);
        copy_str(hd_pack_buf_, sizeof(hd_pack_buf_), cfg.hd_pack_dir);
        buffers_synced_ = true;
    }

    ImGui::NewFrame();
    const ImGuiIO& io = ImGui::GetIO();

    // Top menu bar
    if (ImGui::BeginMainMenuBar()) {
        if (ImGui::BeginMenu("World")) {
            if (ImGui::MenuItem("Worlds Browser...", nullptr, show_worlds_)) show_worlds_ = !show_worlds_;
            if (ImGui::MenuItem(overview_camera ? "Switch to Avatar Camera" : "Switch to Overview Camera", "Tab")) {
                if (cb.on_toggle_camera) cb.on_toggle_camera();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Network")) {
            if (ImGui::MenuItem("Connect / Channel...", nullptr, show_connect_)) show_connect_ = !show_connect_;
            if (irc.is_connected() && ImGui::MenuItem("Disconnect")) {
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
                    scene.loaded() ? scene.name().c_str() : "(none)",
                    active_renderer_name ? active_renderer_name : "?",
                    irc.is_joined() ? irc.channel().c_str() : (irc.is_connected() ? "connected" : "offline"));
        ImGui::EndMainMenuBar();
    }

    // Gesture bar (top-left)
    ImGui::SetNextWindowPos(ImVec2(10, 30), ImGuiCond_FirstUseEver);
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
    ImGui::SetNextWindowPos(ImVec2(std::max(10.0f, io.DisplaySize.x - 290.0f), 30), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(280, 360), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Room & Portals")) {
        if (ImGui::BeginTabBar("RoomTabs")) {
            if (ImGui::BeginTabItem("Members")) {
                const auto members = irc.members();
                ImGui::Text("You: %s (%s)", irc.nick().c_str(), irc.avatar_file().c_str());
                ImGui::Separator();
                for (const auto& m : members) {
                    ImGui::PushID(m.nick.c_str());
                    if (ImGui::Selectable(m.nick.c_str(), std::string(whisper_target_) == m.nick)) {
                        copy_str(whisper_target_, sizeof(whisper_target_), m.nick);
                    }
                    if (m.uses_vchat) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("[%s]", m.avatar_file.empty() ? "vchat" : m.avatar_file.c_str());
                    }
                    if (!m.last_gesture.empty()) {
                        ImGui::SameLine();
                        ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f), "(%s)", m.last_gesture.c_str());
                    }
                    ImGui::PopID();
                }
                if (whisper_target_[0] != '\0') {
                    ImGui::Separator();
                    ImGui::Text("Whisper to %s:", whisper_target_);
                    ImGui::SetNextItemWidth(-60.0f);
                    bool send_w = ImGui::InputText("##whisper", whisper_input_, sizeof(whisper_input_),
                                                   ImGuiInputTextFlags_EnterReturnsTrue);
                    ImGui::SameLine();
                    if (ImGui::Button("Send") || send_w) {
                        if (whisper_input_[0] != '\0' && cb.on_send_whisper) {
                            cb.on_send_whisper(whisper_target_, whisper_input_);
                            whisper_input_[0] = '\0';
                        }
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
                    if (ImGui::Button(label.c_str(), ImVec2(-1, 0))) {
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
    ImGui::SetNextWindowPos(ImVec2(10, std::max(80.0f, io.DisplaySize.y - 220.0f)), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(std::min(760.0f, io.DisplaySize.x - 20.0f), 190), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.78f);
    if (ImGui::Begin("Chat")) {
        ImGui::BeginChild("ChatScroll", ImVec2(0, -32), true);
        for (const auto& ev : chat_log) {
            if (ev.kind == "said") {
                ImGui::TextWrapped("[%s] <%s> %s", ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else if (ev.kind == "whisper") {
                ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.9f, 1.0f), "[%s] (whisper from %s) %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else if (ev.kind == "whispered") {
                ImGui::TextColored(ImVec4(0.9f, 0.7f, 1.0f, 1.0f), "[%s] (whisper to %s) %s",
                                   ev.time_str.c_str(), ev.to.c_str(), ev.text.c_str());
            } else if (ev.kind == "gesture") {
                ImGui::TextColored(ImVec4(0.5f, 1.0f, 0.7f, 1.0f), "[%s] * %s %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.gesture.c_str());
            } else if (ev.kind == "action") {
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "[%s] * %s %s",
                                   ev.time_str.c_str(), ev.who.c_str(), ev.text.c_str());
            } else {
                ImGui::TextDisabled("[%s] [%s] %s %s", ev.time_str.c_str(), ev.kind.c_str(),
                                    ev.who.c_str(), ev.text.empty() ? ev.channel.c_str() : ev.text.c_str());
            }
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();

        ImGui::SetNextItemWidth(-70.0f);
        const bool submitted = ImGui::InputText("##chat_input", chat_input_, sizeof(chat_input_),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (ImGui::Button("Say", ImVec2(60, 0)) || submitted) {
            if (chat_input_[0] != '\0' && cb.on_send_chat) {
                cb.on_send_chat(chat_input_);
                chat_input_[0] = '\0';
            }
        }
    }
    ImGui::End();

    // Status bar (bottom strip) for hovered hotlinks/portals
    if (!hovered_status.empty()) {
        ImGui::SetNextWindowPos(ImVec2(10, io.DisplaySize.y - 28));
        ImGui::SetNextWindowBgAlpha(0.85f);
        ImGui::Begin("##Status", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                     ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::Text("%s", hovered_status.c_str());
        ImGui::End();
    }

    // Optional Worlds Browser
    if (show_worlds_) {
        ImGui::SetNextWindowSize(ImVec2(320, 400), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Worlds Browser", &show_worlds_)) {
            if (discovered_worlds.empty()) {
                ImGui::TextWrapped("No worlds found. Set V-Chat root folder in Settings.");
            }
            for (const auto& wp : discovered_worlds) {
                const std::string wname = fs::path(wp).filename().string();
                if (ImGui::Button(wname.c_str(), ImVec2(-1, 0))) {
                    if (cb.on_open_world) cb.on_open_world(wp);
                }
            }
        }
        ImGui::End();
    }

    // Optional Connect dialog
    if (show_connect_) {
        ImGui::SetNextWindowSize(ImVec2(380, 260), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Connect to IRC", &show_connect_)) {
            ImGui::InputText("Server", server_buf_, sizeof(server_buf_));
            ImGui::InputInt("Port", &cfg.port);
            if (ImGui::Checkbox("TLS (port 6697)", &cfg.tls)) {
                if (cfg.tls && cfg.port == 6667) cfg.port = 6697;
                if (!cfg.tls && cfg.port == 6697) cfg.port = 6667;
            }
            ImGui::InputText("Nick", nick_buf_, sizeof(nick_buf_));
            ImGui::InputText("Channel", channel_buf_, sizeof(channel_buf_));
            ImGui::InputText("Avatar", avatar_buf_, sizeof(avatar_buf_));
            ImGui::Checkbox("UTF-8 chat (disable for pure CP1252)", &cfg.utf8_chat);
            if (ImGui::Button("Connect & Join")) {
                cfg.server = server_buf_;
                cfg.nick = nick_buf_;
                cfg.channel = channel_buf_;
                cfg.avatar = avatar_buf_;
                if (cb.on_connect) cb.on_connect();
            }
            ImGui::SameLine();
            if (irc.is_connected() && ImGui::Button("Join Channel")) {
                cfg.channel = channel_buf_;
                if (cb.on_join_channel) cb.on_join_channel(cfg.channel);
            }
        }
        ImGui::End();
    }

    // Optional Settings & Rebindable Controls dialog
    if (show_settings_) {
        ImGui::SetNextWindowSize(ImVec2(440, 420), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Settings & Rebindable Controls", &show_settings_)) {
            ImGui::InputText("V-Chat Folder", vchat_root_buf_, sizeof(vchat_root_buf_));
            ImGui::InputText("HD Pack Folder", hd_pack_buf_, sizeof(hd_pack_buf_));
            if (ImGui::Button("Apply Folders")) {
                cfg.vchat_root = vchat_root_buf_;
                cfg.hd_pack_dir = hd_pack_buf_;
                if (cb.on_options_changed) cb.on_options_changed();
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
            if (ImGui::SliderFloat("Audio Volume", &cfg.master_volume, 0.0f, 1.0f) ||
                ImGui::Checkbox("Mute Audio", &cfg.muted)) {
                if (cb.on_options_changed) cb.on_options_changed();
            }

            ImGui::Separator();
            ImGui::Text("Accessibility (%s):", AccessibilityManager::tts_backend_name());
            if (ImGui::Checkbox("Text-to-Speech (TTS)", &cfg.accessibility.tts_enabled) ||
                ImGui::Checkbox("Announce gestures in text/TTS", &cfg.accessibility.announce_gestures) ||
                ImGui::Checkbox("Announce arrivals/departures", &cfg.accessibility.announce_arrivals) ||
                ImGui::Checkbox("High-contrast UI theme", &cfg.accessibility.high_contrast) ||
                ImGui::SliderFloat("UI Scale", &cfg.accessibility.ui_scale, 0.9f, 2.0f, "%.2fx")) {
                if (cb.on_options_changed) cb.on_options_changed();
            }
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
                ImGui::SameLine(180);
                if (ImGui::Button(kname, ImVec2(140, 0))) {
                    rebinding_slot_ = i;
                }
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

    if (show_a11y_log_) {
        ImGui::SetNextWindowSize(ImVec2(420, 260), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Accessible Transcript", &show_a11y_log_)) {
            for (const auto& a : a11y_log) {
                ImGui::TextWrapped("[%s] %s", a.category.c_str(), a.text.c_str());
            }
            if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                ImGui::SetScrollHereY(1.0f);
            }
        }
        ImGui::End();
    }

    ImGui::Render();
    return ImGui::GetDrawData();
#else
    (void)cfg; (void)scene; (void)irc; (void)active_renderer_name; (void)hovered_status;
    (void)discovered_worlds; (void)chat_log; (void)a11y_log; (void)overview_camera; (void)cb;
    return nullptr;
#endif
}

} // namespace openvchat
