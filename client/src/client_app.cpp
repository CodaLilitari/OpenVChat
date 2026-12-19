// OpenVChat SDL3 Client — Core application controller implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "client_app.hpp"
#include "classic_layout.hpp"
#include "renderer_classic.hpp"

#include "vchat/avatar.hpp"
#include "vchat/chatproto.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#  include <imgui.h>
#  include <imgui_impl_sdl3.h>
#endif

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#endif

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <shellapi.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace openvchat {

namespace {

constexpr float kPi = 3.14159265358979323846f;

std::string format_num(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.2f", v);
    return std::string(buf);
}

// Compute which avatar frame (0..19) a remote member should show right now:
// active gesture timeline if playing, else Back (1) if facing away from viewer, else Front (0).
int resolve_member_frame(const RemoteMember& m, const RenderCamera& cam) {
    if (m.gesture_active && !m.active_gesture_name.empty()) {
        if (const auto* g = vchat::avatar::find_gesture(m.active_gesture_name)) {
            const auto ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - m.gesture_started).count());
            if (ms < g->length_ms()) {
                return g->frame_at(ms);
            }
        }
    }
    if (m.place.has_value()) {
        // V-Chat heading: direction = (cos(a), 0, sin(a)) where a = heading * 2pi / 256
        const float a = static_cast<float>(m.place->heading) * (2.0f * kPi / 256.0f);
        const float fx = std::cos(a);
        const float fz = std::sin(a);
        const float to_cam_x = cam.x - m.place->x;
        const float to_cam_z = cam.z - m.place->z;
        // If dot(facing, to_camera) < -0.25, viewer is behind this avatar -> show Back frame (1)
        const float len = std::sqrt(to_cam_x * to_cam_x + to_cam_z * to_cam_z);
        if (len > 1e-4f && ((fx * to_cam_x + fz * to_cam_z) / len) < -0.25f) {
            return vchat::avatar::BACK;
        }
    }
    return vchat::avatar::FRONT;
}

} // namespace

ClientApp::~ClientApp() {
    shutdown();
}

bool ClientApp::create_window_for_mode(RendererMode mode, std::string* err_out) {
    if (cfg_.headless) return true;
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    (void)mode;
    window_ = SDL_CreateWindow("OpenVChat (64-bit SDL3)", cfg_.width, cfg_.height, flags);
    if (!window_) {
        if (err_out) *err_out = std::string("SDL_CreateWindow failed: ") + SDL_GetError();
        return false;
    }
    SDL_SetWindowMinimumSize(window_, 540, 360);
    return true;
}

void ClientApp::destroy_window() {
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
}

void ClientApp::open_gamepad_if_available() {
    if (cfg_.headless || gamepad_) return;
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (ids) {
        if (count > 0) {
            gamepad_ = SDL_OpenGamepad(ids[0]);
        }
        SDL_free(ids);
    }
}

void ClientApp::refresh_world_list() {
    discovered_worlds_.clear();
    if (!cfg_.vchat_root.empty()) {
        discovered_worlds_ = vchat::worldfolder::find_worlds(cfg_.vchat_root);
    }
}

void ClientApp::refresh_asset_inventory() {
    asset_setup_.inventory = scan_vchat_assets(cfg_.vchat_root, cfg_.vchat_binaries_dir);
    asset_setup_.open_on_start = (!cfg_.headless && cfg_.vchat_root.empty() && !scene_.loaded());
}

void ClientApp::persist_config_if_interactive() {
    if (cfg_.headless) return;
    const std::string target = cfg_.config_path.empty() ? default_config_path() : cfg_.config_path;
    cfg_.config_path = target;
    (void)cfg_.save_ini(target);
}

void ClientApp::begin_asset_import(const std::string& source_path) {
    if (import_running_.load()) return;
    if (import_thread_.joinable()) import_thread_.join();
    asset_setup_.busy = true;
    asset_setup_.needs_inno_launcher = false;
    asset_setup_.installer_to_launch.clear();
    asset_setup_.status_message = "Importing " + source_path + "...";
    import_running_.store(true);
    const std::string dest = default_vchat_files_dir();
    import_thread_ = std::thread([this, source_path, dest]() {
        AssetImportOutcome outcome = import_vchat_source(source_path, dest);
        {
            std::lock_guard<std::mutex> lk(import_mu_);
            import_outcome_ = std::move(outcome);
            import_finished_ = true;
        }
        import_running_.store(false);
    });
}

void ClientApp::open_folder_dialog(int kind) {
#ifndef __EMSCRIPTEN__
    struct DialogCtx { ClientApp* app; int kind; };
    auto* ctx = new DialogCtx{this, kind};
    const char* default_loc = (kind == 2) ? (cfg_.hd_pack_dir.empty() ? nullptr : cfg_.hd_pack_dir.c_str())
                                          : (cfg_.vchat_root.empty() ? nullptr : cfg_.vchat_root.c_str());
    SDL_ShowOpenFolderDialog(
        [](void* userdata, const char* const* filelist, int /*filter*/) {
            std::unique_ptr<DialogCtx> c(static_cast<DialogCtx*>(userdata));
            if (filelist && filelist[0] && filelist[0][0] != '\0') {
                std::lock_guard<std::mutex> lk(c->app->dialog_mu_);
                c->app->pending_dialog_kind_ = c->kind;
                c->app->pending_dialog_path_ = filelist[0];
            }
        },
        ctx, window_, default_loc, false);
#else
    (void)kind;
#endif
}

void ClientApp::open_archive_dialog() {
#ifndef __EMSCRIPTEN__
    static const SDL_DialogFileFilter kFilters[] = {
        {"V-Chat installers & archives", "zip;exe;cab"},
        {"ZIP archives", "zip"},
        {"Windows installers", "exe"},
        {"Microsoft CAB archives", "cab"},
        {"All files", "*"},
    };
    struct DialogCtx { ClientApp* app; };
    auto* ctx = new DialogCtx{this};
    SDL_ShowOpenFileDialog(
        [](void* userdata, const char* const* filelist, int /*filter*/) {
            std::unique_ptr<DialogCtx> c(static_cast<DialogCtx*>(userdata));
            if (filelist && filelist[0] && filelist[0][0] != '\0') {
                std::lock_guard<std::mutex> lk(c->app->dialog_mu_);
                c->app->pending_dialog_kind_ = 3;
                c->app->pending_dialog_path_ = filelist[0];
            }
        },
        ctx, window_, kFilters, static_cast<int>(sizeof(kFilters) / sizeof(kFilters[0])), nullptr, false);
#endif
}

void ClientApp::poll_pending_dialogs_and_imports() {
    int dkind = 0;
    std::string dpath;
    {
        std::lock_guard<std::mutex> lk(dialog_mu_);
        if (pending_dialog_kind_ != 0) {
            dkind = pending_dialog_kind_;
            dpath = std::move(pending_dialog_path_);
            pending_dialog_kind_ = 0;
            pending_dialog_path_.clear();
        }
    }
    if (dkind == 1 && !dpath.empty()) {
        begin_asset_import(dpath);
    } else if (dkind == 2 && !dpath.empty()) {
        cfg_.hd_pack_dir = dpath;
        ui_.resync_paths(cfg_);
        persist_config_if_interactive();
    } else if (dkind == 3 && !dpath.empty()) {
        begin_asset_import(dpath);
    }

    bool done = false;
    AssetImportOutcome outcome;
    {
        std::lock_guard<std::mutex> lk(import_mu_);
        if (import_finished_) {
            outcome = std::move(import_outcome_);
            import_finished_ = false;
            done = true;
        }
    }
    if (done) {
        if (import_thread_.joinable()) import_thread_.join();
        asset_setup_.busy = false;
        asset_setup_.needs_inno_launcher = outcome.needs_inno_launcher;
        asset_setup_.installer_to_launch = outcome.installer_to_launch;
        asset_setup_.status_message = outcome.message;
        if (outcome.ok) {
            cfg_.vchat_root = outcome.vchat_root;
            cfg_.vchat_binaries_dir = outcome.binaries_dir;
            asset_setup_.inventory = outcome.inventory;
            asset_setup_.open_on_start = false;
            ui_.resync_paths(cfg_);
            persist_config_if_interactive();
            refresh_world_list();
            if (!scene_.loaded()) {
                if (auto lobby = vchat::worldfolder::find_world_by_name(cfg_.vchat_root, "Lobby")) {
                    (void)load_world(*lobby);
                } else if (!discovered_worlds_.empty()) {
                    (void)load_world(discovered_worlds_.front());
                }
            }
        }
    }
}

bool ClientApp::init(const ClientConfig& cfg, std::string* err_out) {
    cfg_ = cfg;
    scene_.set_avatar_profile(cfg_.config_path);
    quit_requested_ = false;
    elapsed_ = 0.0f;

    SDL_InitFlags flags = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD;
    if (cfg_.headless) {
        // Headless still initializes VIDEO so SDL3 GPU Vulkan/Metal works if available.
        flags = SDL_INIT_VIDEO;
    }
    if (!SDL_Init(flags)) {
        if (!cfg_.headless) {
            if (err_out) *err_out = std::string("SDL_Init failed: ") + SDL_GetError();
            return false;
        }
        // In CI without any display server, retry with dummy video driver so software paths run.
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            if (err_out) *err_out = std::string("SDL_Init(dummy) failed: ") + SDL_GetError();
            return false;
        }
    }
    sdl_inited_ = true;

    if (!create_window_for_mode(cfg_.renderer, err_out)) {
        return false;
    }

    ui_.init(cfg_.headless, cfg_.config_path);

    if (!switch_renderer(cfg_.renderer, err_out)) {
        return false;
    }

    audio_.init(cfg_.headless);
    audio_.set_volume(cfg_.master_volume);
    audio_.set_muted(cfg_.muted);
    a11y_.init(cfg_.accessibility, cfg_.headless);
    open_gamepad_if_available();
    refresh_world_list();
    if (!cfg_.headless) {
        refresh_asset_inventory();
    }

    // Wire channel topic -> world load request (handled safely on main thread).
    irc_->on_topic_world = [this](const std::string& wname) {
        std::lock_guard<std::mutex> lk(topic_mu_);
        pending_topic_world_ = wname;
    };

    // Load initial world if specified (or Lobby from vchat_root).
    if (!cfg_.initial_world.empty()) {
        std::string werr;
        if (!load_world(cfg_.initial_world, &werr)) {
            if (err_out) *err_out = werr;
            return false;
        }
    } else if (!cfg_.vchat_root.empty()) {
        if (auto lobby = vchat::worldfolder::find_world_by_name(cfg_.vchat_root, "Lobby")) {
            (void)load_world(*lobby);
        } else if (!discovered_worlds_.empty()) {
            (void)load_world(discovered_worlds_.front());
        }
    }

    // Start Lane C loopback agent bridge if requested.
    if (cfg_.agent_port > 0) {
        if (!agent_bridge_.start(cfg_.agent_port, cfg_.agent_token)) {
            if (err_out) *err_out = "failed to bind agent bridge on 127.0.0.1:" + std::to_string(cfg_.agent_port);
            return false;
        }
    }

    // Auto-connect to IRC server if provided via CLI.
    if (!cfg_.server.empty()) {
        IrcSession::ConnectParams cp;
        cp.server = cfg_.server;
        cp.port = cfg_.port;
        cp.tls = cfg_.tls;
        cp.password = cfg_.server_password;
        cp.nick = cfg_.nick;
        cp.avatar = cfg_.avatar;
        cp.worlds_root = cfg_.vchat_root;
        cp.utf8_chat = cfg_.utf8_chat;
        std::string cerr;
        if (!irc_->connect(cp, &cerr) ||
            (!cfg_.channel.empty() && !irc_->join(cfg_.channel, 10000, &cerr)))
            report_error(cerr.empty() ? "Could not enter the room." : cerr);
    }

    return true;
}

#ifndef __EMSCRIPTEN__
void ClientApp::begin_login(IrcSession::ConnectParams params, std::string channel) {
    if (candidate_) return;
    irc_->disconnect();
    // Existing chat and the active object stay on this thread. Only publish
    // the new session after the worker has finished registration and JOIN.
    cancel_requested_ = false;
    try {
        candidate_ = irc_->login_candidate();
        login_ = std::async(std::launch::async,
            [next = candidate_.get(), cp = std::move(params), room = std::move(channel)] {
                std::string error;
                if (!next->connect(cp, &error) ||
                    (!room.empty() && !next->join(room, 10000, &error))) {
                    if (error.empty()) error = "Could not enter the room.";
                }
                return error;
            });
    } catch (const std::exception& e) {
        candidate_.reset();
        report_error(e.what());
    }
}

void ClientApp::cancel_login() {
    if (!candidate_) return;
    cancel_requested_ = true;
    candidate_->cancel_login();
}

void ClientApp::finish_login(bool wait) {
    if (!candidate_) return;
    if (!wait && login_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    std::string error;
    bool failed = false;
    try {
        error = login_.get();
    } catch (const std::exception& e) {
        failed = true;
        error = e.what();
    }
    if (cancel_requested_ || failed || !candidate_->is_connected()) {
        // Join the reader before clearing a topic queued by a late reply.
        candidate_.reset();
        std::lock_guard<std::mutex> lk(topic_mu_);
        pending_topic_world_.clear();
    } else {
        irc_ = std::move(candidate_);
        if (irc_->avatar_file() != cfg_.avatar)
            irc_->set_avatar(cfg_.avatar, scene_.folder() ? scene_.folder()->folder() : "");
    }
    if (!cancel_requested_ && !error.empty()) report_error(error);
}
#endif

void ClientApp::shutdown() {
#ifndef __EMSCRIPTEN__
    cancel_login();
    finish_login(true);
#endif
    if (import_thread_.joinable()) {
        import_thread_.join();
    }
    agent_bridge_.stop();
    irc_->disconnect();
    a11y_.shutdown();
    audio_.shutdown();
    if (renderer_) {
        renderer_->shutdown();
        renderer_.reset();
    }
    ui_.shutdown();
    if (gamepad_) {
        SDL_CloseGamepad(gamepad_);
        gamepad_ = nullptr;
    }
    destroy_window();
    if (sdl_inited_) {
        SDL_Quit();
        sdl_inited_ = false;
    }
}

bool ClientApp::switch_renderer(RendererMode mode, std::string* err_out) {
    if (renderer_) {
        renderer_->shutdown();
        renderer_.reset();
    }
    cfg_.renderer = mode;
    renderer_ = (mode == RendererMode::Classic) ? create_classic_renderer() : create_modern_renderer();

    int w = cfg_.width;
    int h = cfg_.height;
    if (window_) {
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        if (w <= 0 || h <= 0) { w = cfg_.width; h = cfg_.height; }
    }
    RenderOptions ropts;
    ropts.classic_palette = cfg_.classic_palette;
    ropts.msaa_samples = cfg_.msaa_samples;
    return renderer_->init(window_, w, h, cfg_.headless, ropts, err_out);
}

void ClientApp::go_to_entry() {
    if (!scene_.folder()) return;
    overview_mode_ = false;
    hovered_hotlink_ = -1;
    hovered_status_.clear();
    const auto ep = scene_.folder()->entry_viewpoint();
    avatar_cam_.x = static_cast<float>(ep.x);
    avatar_cam_.y = static_cast<float>(ep.y);
    avatar_cam_.z = static_cast<float>(ep.z);
    avatar_cam_.yaw = static_cast<float>(ep.bearing * kPi / 180.0);
    avatar_cam_.pitch = 0.0f;
    announce_position();
}

void ClientApp::move_to_member(const RemoteMember& member) {
    if (!scene_.folder() || !member.place || !irc_->is_joined()) return;
    const auto& place=*member.place;
    const double dx=double(place.x)-avatar_cam_.x, dz=double(place.z)-avatar_cam_.z;
    const double distance=std::hypot(dx,dz);
    if (!std::isfinite(distance)) return;
    overview_mode_=false;
    // Stop at a comfortable viewing distance, respecting the world's walls.
    if (distance>1.5) {
        const auto dest=scene_.folder()->clip_move(avatar_cam_.x,avatar_cam_.z,
            place.x-1.5*dx/distance,place.z-1.5*dz/distance);
        avatar_cam_.x=static_cast<float>(dest.x);
        avatar_cam_.z=static_cast<float>(dest.z);
    }
    if (distance>0.001) avatar_cam_.yaw=static_cast<float>(std::atan2(dx,dz));
    avatar_cam_.pitch=0;
    hovered_hotlink_=-1;
    hovered_status_.clear();
    announce_position();
}

void ClientApp::announce_position() {
    vchat::chatproto::Place p;
    p.x = avatar_cam_.x;
    p.y = avatar_cam_.y;
    p.z = avatar_cam_.z;
    p.heading = vchat::chatproto::heading_from_bearing(avatar_cam_.yaw * 180.0 / kPi);
    irc_->update_place(p, true);
}

bool ClientApp::load_world(const std::string& world_path_or_name, std::string* err_out) {
    if (!scene_.load(world_path_or_name, cfg_.vchat_root, cfg_.hd_pack_dir, err_out)) {
        return false;
    }
    if (renderer_ && renderer_->mode() == RendererMode::Classic)
        static_cast<ClassicRenderer*>(renderer_.get())->reset_portrait();

    if (scene_.folder()) {
        audio_.load_world_sounds(*scene_.folder(), cfg_.vchat_root);
        irc_->set_avatar(cfg_.avatar, scene_.folder()->folder());
    }
    go_to_entry();
    if (auto ov = scene_.folder()->viewpoint("camera1")) {
        overview_cam_.x = static_cast<float>(ov->x);
        overview_cam_.y = static_cast<float>(ov->y);
        overview_cam_.z = static_cast<float>(ov->z);
        overview_cam_.yaw = static_cast<float>(ov->bearing * kPi / 180.0);
        overview_cam_.pitch = -0.15f;
    } else {
        overview_cam_ = avatar_cam_;
        overview_cam_.y += 5.0f;
        overview_cam_.pitch = -0.35f;
    }

    size_t portal_count = 0;
    for (const auto& l : scene_.hotlinks()) {
        if (l.kind == vchat::hotlinks::kPortal) ++portal_count;
    }
    a11y_.announce_world(scene_.name(), portal_count);

    return true;
}

RenderCamera ClientApp::active_camera() const {
    RenderCamera cam = overview_mode_ ? overview_cam_ : avatar_cam_;
    // Stock 2.0.0.220 magnifies the scene with pane width. Increasing only
    // the height reveals more above and below. Convert that horizontal
    // field of view to the vertical angle used by both rendering and picking.
    const Pane view = ui_.classic_viewport();
    if (cfg_.renderer == RendererMode::Classic && !cfg_.headless && view.w > 0 && view.h > 0) {
        cam.fov_deg = std::atan2(float(view.h), 2.f * view.w) * (360.f / kPi);
    }
    return cam;
}

void ClientApp::handle_chat_command(const std::string& input) {
    if (input.empty()) return;
    if (input.rfind("/me ", 0) == 0) {
        const std::string act = input.substr(4);
        if (vchat::chatproto::gesture_action(act).has_value()) {
            irc_->send_gesture(act);
        } else {
            irc_->send_action(act);
        }
    } else if (input.rfind("/w ", 0) == 0 || input.rfind("/msg ", 0) == 0) {
        const size_t sp1 = input.find(' ');
        const size_t sp2 = input.find(' ', sp1 + 1);
        if (sp2 != std::string::npos) {
            irc_->whisper(input.substr(sp1 + 1, sp2 - sp1 - 1), input.substr(sp2 + 1));
        }
    } else if (input.rfind("/join ", 0) == 0) {
        std::string error;
        if (!irc_->join(input.substr(6), 10000, &error)) report_error(error);
    } else if (input.rfind("/world ", 0) == 0) {
        std::string error;
        if (!load_world(input.substr(7), &error)) report_error(error);
    } else if (input.rfind("/gesture ", 0) == 0) {
        irc_->send_gesture(input.substr(9));
    } else {
        irc_->say(input);
    }
}

void ClientApp::activate_hotlink(int hotlink_idx) {
    if (hotlink_idx < 0 || static_cast<size_t>(hotlink_idx) >= scene_.hotlinks().size()) return;
    // A portal may replace the entire scene before we read its destination.
    const auto link = scene_.hotlinks()[static_cast<size_t>(hotlink_idx)];
    if (link.kind == vchat::hotlinks::kWebLink) {
        if (!link.address.empty() && !cfg_.headless) {
            SDL_OpenURL(link.address.c_str());
        }
        return;
    }
    if (link.kind == vchat::hotlinks::kPortal) {
        if (!link.enabled) {
            ClientEvent ev;
            ev.kind = "notice";
            ev.text = "Portal " + link.object + " is disabled.";
            chat_log_.push_back(std::move(ev));
            return;
        }
        audio_.trigger("PORTAL");
        if (irc_->is_connected() && !link.channel.empty()) {
            (void)irc_->join(link.channel);
        }
        // Also try loading matching local world folder by channel name (`#V-ChatLobby` -> `Lobby`).
        if (!cfg_.vchat_root.empty() && !link.channel.empty()) {
            std::string wname = link.channel;
            while (!wname.empty() && (wname[0] == '#' || wname[0] == '&')) wname.erase(wname.begin());
            const std::string low = vchat::ascii_lower(wname);
            if (low.rfind("v-chat", 0) == 0) wname = wname.substr(6);
            else if (low.rfind("vchat", 0) == 0) wname = wname.substr(5);
            if (!wname.empty()) {
                (void)load_world(wname);
            }
        }
        if (link.destination.has_value()) {
            const auto& d = *link.destination;
            avatar_cam_.x = static_cast<float>(d[0]);
            avatar_cam_.y = static_cast<float>(d[1]);
            avatar_cam_.z = static_cast<float>(d[2]);
            if (std::hypot(d[3], d[5]) > 1e-4) {
                avatar_cam_.yaw = static_cast<float>(vchat::worldfolder::bearing_from_dir(d[3], d[5]) * kPi / 180.0);
            }
        }
    }
}

void ClientApp::handle_sdl_events(bool& running) {
    if (cfg_.headless) return;
    auto pick = [this](float x, float y) -> std::optional<PickHit> {
        if (!window_ || !scene_.loaded() || ui_.wants_mouse()) return std::nullopt;
        int w = 0, h = 0;
        SDL_GetWindowSize(window_, &w, &h);
        Pane view{0, 0, w, h};
#ifdef OPENVCHAT_HAS_IMGUI
        if (cfg_.renderer == RendererMode::Classic)
            view = ui_.classic_viewport();
#endif
        if (!view.contains(x, y)) return std::nullopt;
        return scene_.pick_hotlink(active_camera(), view.w, view.h, x - view.x, y - view.y);
    };
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
#ifdef OPENVCHAT_HAS_IMGUI
        if (ImGui::GetCurrentContext()) {
            ImGui_ImplSDL3_ProcessEvent(&ev);
        }
#endif
        switch (ev.type) {
#if defined(OPENVCHAT_HAS_IMGUI) && !defined(__EMSCRIPTEN__)
            case SDL_EVENT_DROP_FILE:
                if (cfg_.renderer == RendererMode::Classic && ev.drop.data)
                    ui_.offer_custom_avatar(ev.drop.data);
                break;
#endif
            case SDL_EVENT_QUIT:
                running = false;
                quit_requested_ = true;
                break;
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            case SDL_EVENT_WINDOW_RESIZED: {
                int pw = 0, ph = 0;
                SDL_GetWindowSizeInPixels(window_, &pw, &ph);
                if (renderer_ && pw > 0 && ph > 0) {
                    renderer_->resize(pw, ph);
                }
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED:
                open_gamepad_if_available();
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (gamepad_ && SDL_GetGamepadID(gamepad_) == ev.gdevice.which) {
                    SDL_CloseGamepad(gamepad_);
                    gamepad_ = nullptr;
                }
                break;
            case SDL_EVENT_KEY_DOWN:
                // Let Classic handle Ctrl accelerators and Alt menu access
                // without also firing mapped gestures or movement.
                if (cfg_.renderer == RendererMode::Classic && (ev.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) break;
                if (!ui_.wants_keyboard() && !ev.key.repeat) {
                    const SDL_Scancode sc = ev.key.scancode;
                    if (sc == cfg_.keys.focus_chat) {
                        ui_.focus_chat();
                    } else if (sc == cfg_.keys.toggle_camera) {
                        overview_mode_ = !overview_mode_;
                    } else if (sc == cfg_.keys.toggle_renderer) {
                        const RendererMode next = (cfg_.renderer == RendererMode::Classic)
                            ? RendererMode::Modern : RendererMode::Classic;
                        (void)switch_renderer(next);
                    } else if (sc == cfg_.keys.gesture_wave) gesture("wave");
                    else if (sc == cfg_.keys.gesture_happy) gesture("happy");
                    else if (sc == cfg_.keys.gesture_flirt) gesture("flirt");
                    else if (sc == cfg_.keys.gesture_shrug) gesture("shrug");
                    else if (sc == cfg_.keys.gesture_sad) gesture("sad");
                    else if (sc == cfg_.keys.gesture_angry) gesture("angry");
                    else if (sc == cfg_.keys.gesture_silly) gesture("silly");
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                if (!ui_.wants_mouse()) {
                    if (ev.button.button == SDL_BUTTON_RIGHT) {
                        mouse_looking_ = true;
                    } else if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (auto hit = pick(ev.button.x, ev.button.y)) activate_hotlink(hit->hotlink_index);
                    }
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (ev.button.button == SDL_BUTTON_RIGHT) {
                    mouse_looking_ = false;
                }
                break;
            case SDL_EVENT_MOUSE_MOTION:
                if (mouse_looking_) {
                    avatar_cam_.yaw += ev.motion.xrel * 0.005f;
                    avatar_cam_.pitch = std::clamp(avatar_cam_.pitch - ev.motion.yrel * 0.004f, -1.2f, 1.2f);
                } else {
                    auto hit = pick(ev.motion.x, ev.motion.y);
                    if (hit.has_value()) {
                        hovered_hotlink_ = hit->hotlink_index;
                        const auto& l = scene_.hotlinks()[static_cast<size_t>(hovered_hotlink_)];
                        hovered_status_ = l.description.empty()
                            ? (l.kind + ": " + l.object)
                            : l.description;
                    } else {
                        hovered_hotlink_ = -1;
                        hovered_status_.clear();
                    }
                }
                break;
            default:
                break;
        }
    }
}

void ClientApp::gesture(const std::string& name) {
    ui_.preview_gesture(name);
    irc_->send_gesture(name);
    a11y_.announce_gesture(irc_->is_connected() ? irc_->nick() : cfg_.nick, name);
}

void ClientApp::update_movement(float dt) {
    if (cfg_.headless || ui_.wants_keyboard()) return;
    if (cfg_.renderer == RendererMode::Classic && (SDL_GetModState() & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) return;

    int num_keys = 0;
    const bool* keys = SDL_GetKeyboardState(&num_keys);
    auto held = [&](SDL_Scancode sc) {
        return sc > 0 && static_cast<int>(sc) < num_keys && keys[sc];
    };

    float forward = 0.0f;
    float strafe = 0.0f;
    float turn = 0.0f;
    float climb = 0.0f;

    if (held(cfg_.keys.move_forward) || held(SDL_SCANCODE_UP)) forward += 1.0f;
    if (held(cfg_.keys.move_backward) || held(SDL_SCANCODE_DOWN)) forward -= 1.0f;
    if (held(cfg_.keys.turn_left) || held(SDL_SCANCODE_LEFT)) turn -= 1.0f;
    if (held(cfg_.keys.turn_right) || held(SDL_SCANCODE_RIGHT)) turn += 1.0f;
    if (held(cfg_.keys.strafe_left)) strafe -= 1.0f;
    if (held(cfg_.keys.strafe_right)) strafe += 1.0f;
    if (held(cfg_.keys.move_up)) climb += 1.0f;
    if (held(cfg_.keys.move_down)) climb -= 1.0f;

    // Gamepad analog sticks + triggers
    if (gamepad_) {
        auto axis = [&](SDL_GamepadAxis a) {
            const float v = static_cast<float>(SDL_GetGamepadAxis(gamepad_, a)) / 32767.0f;
            return (std::fabs(v) > 0.18f) ? v : 0.0f;
        };
        forward -= axis(SDL_GAMEPAD_AXIS_LEFTY);
        strafe += axis(SDL_GAMEPAD_AXIS_LEFTX);
        turn += axis(SDL_GAMEPAD_AXIS_RIGHTX);
        avatar_cam_.pitch = std::clamp(avatar_cam_.pitch - axis(SDL_GAMEPAD_AXIS_RIGHTY) * 1.4f * dt, -1.2f, 1.2f);
    }

    const float move_speed = 4.5f;
    const float turn_speed = 1.9f;
    avatar_cam_.yaw += turn * turn_speed * dt;

    const float sy = std::sin(avatar_cam_.yaw);
    const float cy = std::cos(avatar_cam_.yaw);
    const float dx = (sy * forward + cy * strafe) * move_speed * dt;
    const float dz = (cy * forward - sy * strafe) * move_speed * dt;
    const float dy = climb * 2.5f * dt;

    if (std::fabs(dx) > 1e-6f || std::fabs(dz) > 1e-6f || std::fabs(dy) > 1e-6f) {
        float nx = avatar_cam_.x + dx;
        float nz = avatar_cam_.z + dz;
        float ny = avatar_cam_.y + dy;
        if (scene_.folder()) {
            const auto mv = scene_.folder()->clip_move(avatar_cam_.x, avatar_cam_.z, nx, nz);
            nx = static_cast<float>(mv.x);
            nz = static_cast<float>(mv.z);
            ny = static_cast<float>(scene_.folder()->clamp_y(ny));
            if (mv.blocked) {
                const auto now = std::chrono::steady_clock::now();
                if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_collide_sfx_).count() > 500) {
                    audio_.trigger("COLLIDE");
                    last_collide_sfx_ = now;
                }
            }
        }
        avatar_cam_.x = nx;
        avatar_cam_.y = ny;
        avatar_cam_.z = nz;

        // Check walk-in portals (`portal01`, etc.) with 2s cooldown.
        if (auto pidx = scene_.check_walk_in_portal(nx, nz)) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_portal_time_).count() > 2000) {
                last_portal_time_ = now;
                activate_hotlink(*pidx);
            }
        }
    }

    // Update IRC place (rate-limited inside IrcSession to V-Chat 2.0's adaptive interval).
    vchat::chatproto::Place p;
    p.x = avatar_cam_.x;
    p.y = avatar_cam_.y;
    p.z = avatar_cam_.z;
    p.heading = vchat::chatproto::heading_from_bearing(avatar_cam_.yaw * 180.0 / kPi);
    irc_->update_place(p, false);
}

void ClientApp::sync_irc_events() {
    const auto fresh = irc_->events_since(last_seen_event_);
    for (const auto& ev : fresh) {
        last_seen_event_ = std::max(last_seen_event_, ev.seq);
        chat_log_.push_back(ev);
        // Preserve our display name on these lines across later reconnects.
        if (ev.kind == "whispered") chat_log_.back().who = irc_->nick();
        if (ev.kind == "whisper") chat_log_.back().to = irc_->nick();
        if (ev.kind == "arrived") {
            audio_.trigger("ENTRY");
            a11y_.announce_arrival(ev.who, true);
        } else if (ev.kind == "left") {
            audio_.trigger("EXIT");
            a11y_.announce_arrival(ev.who, false);
        } else if (ev.kind == "said") {
            a11y_.announce_chat(ev.who, ev.text);
        } else if (ev.kind == "whisper") {
            a11y_.announce_whisper(ev.who, ev.text);
        } else if (ev.kind == "gesture") {
            a11y_.announce_gesture(ev.who, ev.gesture);
        } else if (ev.kind == "action") {
            a11y_.announce_gesture(ev.who, ev.text);
        }
    }
    while (chat_log_.size() > 300) {
        chat_log_.erase(chat_log_.begin());
    }

#ifndef __EMSCRIPTEN__
    if (candidate_) return; // Wait to publish or discard the candidate's topic.
#endif
    // Process topic-driven world switches safely on main thread.
    std::string target_world;
    {
        std::lock_guard<std::mutex> lk(topic_mu_);
        if (!pending_topic_world_.empty()) {
            target_world = std::move(pending_topic_world_);
            pending_topic_world_.clear();
        }
    }
    if (!target_world.empty() && vchat::ascii_lower(target_world) != vchat::ascii_lower(scene_.name())) {
        (void)load_world(target_world);
    }
}

std::vector<AvatarBillboard> ClientApp::build_billboards() const {
    const auto cam = active_camera();
    std::vector<AvatarBillboard> out;
    for (const auto& m : irc_->members()) {
        if (!m.place.has_value()) continue;
        AvatarBillboard bb;
        bb.nick = m.nick;
        bb.avatar_file = m.avatar_file.empty() ? "Default.png" : m.avatar_file;
        bb.x = m.place->x;
        bb.y = m.place->y;
        bb.z = m.place->z;
        bb.frame_index = resolve_member_frame(m, cam);
        bb.is_back_view = (bb.frame_index == vchat::avatar::BACK);
        out.push_back(std::move(bb));
    }
    return out;
}

std::string ClientApp::build_state_json() const {
    const double bearing = std::fmod(avatar_cam_.yaw * 180.0 / kPi, 360.0);
    const double norm_bearing = (bearing < 0.0) ? bearing + 360.0 : bearing;
    std::ostringstream oss;
    oss << "{\"ok\":true"
        << ",\"nick\":\"" << AgentBridge::json_escape(irc_->nick()) << "\""
        << ",\"server\":\"" << AgentBridge::json_escape(irc_->server()) << ":" << irc_->port() << "\""
        << ",\"connected\":" << (irc_->is_connected() ? "true" : "false")
        << ",\"channel\":\"" << AgentBridge::json_escape(irc_->channel()) << "\""
        << ",\"world\":\"" << AgentBridge::json_escape(scene_.name()) << "\""
        << ",\"renderer\":\"" << AgentBridge::json_escape(renderer_ ? renderer_->backend_name() : "none") << "\""
        << ",\"camera_mode\":\"" << (overview_mode_ ? "overview" : "avatar") << "\""
        << ",\"me\":{\"at\":[" << format_num(avatar_cam_.x) << "," << format_num(avatar_cam_.y)
        << "," << format_num(avatar_cam_.z) << "]"
        << ",\"bearing\":" << format_num(norm_bearing)
        << ",\"facing\":\"" << vchat::worldfolder::compass_from_bearing(norm_bearing) << "\""
        << ",\"avatar\":\"" << AgentBridge::json_escape(irc_->avatar_file()) << "\"}"
        << ",\"people\":[";
    const auto members = irc_->members();
    for (size_t i = 0; i < members.size(); ++i) {
        const auto& m = members[i];
        if (i > 0) oss << ",";
        oss << "{\"nick\":\"" << AgentBridge::json_escape(m.nick) << "\""
            << ",\"uses_vchat\":" << (m.uses_vchat ? "true" : "false");
        if (!m.avatar_file.empty()) {
            oss << ",\"avatar\":\"" << AgentBridge::json_escape(m.avatar_file) << "\"";
        }
        if (m.place.has_value()) {
            const double dx = m.place->x - avatar_cam_.x;
            const double dz = m.place->z - avatar_cam_.z;
            const double dist = std::hypot(dx, dz);
            const double mb = m.place->bearing();
            const char* dir_str = (dist > 0.05)
                ? vchat::worldfolder::compass_from_bearing(vchat::worldfolder::bearing_from_dir(dx, dz))
                : "here";
            oss << ",\"at\":[" << format_num(m.place->x) << "," << format_num(m.place->y)
                << "," << format_num(m.place->z) << "]"
                << ",\"facing\":\"" << vchat::worldfolder::compass_from_bearing(mb) << "\""
                << ",\"distance\":" << format_num(dist)
                << ",\"direction\":\"" << dir_str << "\"";
        }
        if (!m.last_gesture.empty()) {
            oss << ",\"last_gesture\":\"" << AgentBridge::json_escape(m.last_gesture) << "\"";
        }
        oss << "}";
    }
    oss << "],\"portals\":[";
    bool first_p = true;
    for (const auto& l : scene_.hotlinks()) {
        if (l.kind != vchat::hotlinks::kPortal) continue;
        if (!first_p) oss << ",";
        first_p = false;
        oss << "{\"object\":\"" << AgentBridge::json_escape(l.object) << "\""
            << ",\"leads_to\":\"" << AgentBridge::json_escape(l.channel) << "\""
            << ",\"server\":\"" << AgentBridge::json_escape(l.server) << "\""
            << ",\"walk_in\":" << (l.walk_in ? "true" : "false")
            << ",\"enabled\":" << (l.enabled ? "true" : "false") << "}";
    }
    oss << "],\"events\":[";
    const size_t ev_start = chat_log_.size() > 50 ? chat_log_.size() - 50 : 0;
    for (size_t i = ev_start; i < chat_log_.size(); ++i) {
        const auto& e = chat_log_[i];
        if (i > ev_start) oss << ",";
        oss << "{\"n\":" << e.seq
            << ",\"kind\":\"" << AgentBridge::json_escape(e.kind) << "\""
            << ",\"time\":\"" << AgentBridge::json_escape(e.time_str) << "\""
            << ",\"who\":\"" << AgentBridge::json_escape(e.who) << "\""
            << ",\"text\":\"" << AgentBridge::json_escape(e.text) << "\""
            << ",\"gesture\":\"" << AgentBridge::json_escape(e.gesture) << "\"}";
    }
    oss << "],\"accessibility\":[";
    const auto a11y_items = a11y_.recent(30);
    for (size_t i = 0; i < a11y_items.size(); ++i) {
        if (i > 0) oss << ",";
        oss << "{\"seq\":" << a11y_items[i].seq
            << ",\"category\":\"" << AgentBridge::json_escape(a11y_items[i].category) << "\""
            << ",\"text\":\"" << AgentBridge::json_escape(a11y_items[i].text) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

void ClientApp::handle_agent_command(const std::string& body_json, int& status_code, std::string& resp_json) {
    const std::string op = AgentBridge::json_get_string(body_json, "op");
    if (op == "say") {
        const std::string text = AgentBridge::json_get_string(body_json, "text");
        if (!irc_->say(text)) {
            status_code = 400;
            resp_json = "{\"error\":\"not joined to a channel\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "whisper") {
        const std::string nick = AgentBridge::json_get_string(body_json, "nick");
        const std::string text = AgentBridge::json_get_string(body_json, "text");
        if (!irc_->whisper(nick, text)) {
            status_code = 400;
            resp_json = "{\"error\":\"not connected\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "gesture") {
        const std::string g = AgentBridge::json_get_string(body_json, "gesture");
        if (!irc_->send_gesture(g)) {
            status_code = 400;
            resp_json = "{\"error\":\"unknown gesture or not joined\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "walk") {
        double tx = avatar_cam_.x, tz = avatar_cam_.z;
        AgentBridge::json_get_double(body_json, "x", tx);
        AgentBridge::json_get_double(body_json, "z", tz);
        const double dx = tx - avatar_cam_.x;
        const double dz = tz - avatar_cam_.z;
        if (std::hypot(dx, dz) > 1e-4) {
            avatar_cam_.yaw = static_cast<float>(vchat::worldfolder::bearing_from_dir(dx, dz) * kPi / 180.0);
        }
        if (scene_.folder()) {
            const auto mv = scene_.folder()->clip_move(avatar_cam_.x, avatar_cam_.z, tx, tz);
            avatar_cam_.x = static_cast<float>(mv.x);
            avatar_cam_.z = static_cast<float>(mv.z);
        } else {
            avatar_cam_.x = static_cast<float>(tx);
            avatar_cam_.z = static_cast<float>(tz);
        }
        vchat::chatproto::Place p{
            avatar_cam_.x, avatar_cam_.y, avatar_cam_.z,
            vchat::chatproto::heading_from_bearing(avatar_cam_.yaw * 180.0 / kPi)
        };
        irc_->update_place(p, true);
        resp_json = build_state_json();
        return;
    }
    if (op == "face") {
        double bearing = 0.0;
        AgentBridge::json_get_double(body_json, "bearing", bearing);
        avatar_cam_.yaw = static_cast<float>(bearing * kPi / 180.0);
        vchat::chatproto::Place p{
            avatar_cam_.x, avatar_cam_.y, avatar_cam_.z,
            vchat::chatproto::heading_from_bearing(bearing)
        };
        irc_->update_place(p, true);
        resp_json = build_state_json();
        return;
    }
    if (op == "load_world") {
        const std::string w = AgentBridge::json_get_string(body_json, "world");
        std::string err;
        if (!load_world(w, &err)) {
            status_code = 400;
            resp_json = "{\"error\":\"" + AgentBridge::json_escape(err) + "\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "set_renderer") {
        const std::string m = vchat::ascii_lower(AgentBridge::json_get_string(body_json, "mode"));
        const RendererMode target = (m == "classic") ? RendererMode::Classic : RendererMode::Modern;
        std::string err;
        if (!switch_renderer(target, &err)) {
            status_code = 500;
            resp_json = "{\"error\":\"" + AgentBridge::json_escape(err) + "\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "set_camera") {
        const std::string m = vchat::ascii_lower(AgentBridge::json_get_string(body_json, "mode"));
        if (m == "overview") overview_mode_ = true;
        else if (m == "avatar") overview_mode_ = false;
        double pitch_deg = 0.0;
        if (AgentBridge::json_get_double(body_json, "pitch", pitch_deg)) {
            const float rad = static_cast<float>(std::clamp(pitch_deg, -80.0, 80.0) * kPi / 180.0);
            if (overview_mode_) overview_cam_.pitch = rad;
            else avatar_cam_.pitch = rad;
        }
        double y_val = 0.0;
        if (AgentBridge::json_get_double(body_json, "y", y_val) && !overview_mode_) {
            avatar_cam_.y = static_cast<float>(scene_.loaded() ? scene_.folder()->clamp_y(y_val) : y_val);
        }
        resp_json = build_state_json();
        return;
    }
#ifndef __EMSCRIPTEN__
    if (candidate_ && (op == "connect" || op == "join" || op == "leave")) {
        status_code = 409;
        resp_json = "{\"error\":\"interactive connection pending\"}";
        return;
    }
#endif
    if (op == "connect") {
        IrcSession::ConnectParams cp;
        cp.server = AgentBridge::json_get_string(body_json, "server");
        double port_d = 6667;
        if (AgentBridge::json_get_double(body_json, "port", port_d)) cp.port = static_cast<int>(port_d);
        AgentBridge::json_get_bool(body_json, "tls", cp.tls);
        cp.nick = AgentBridge::json_get_string(body_json, "nick");
        if (cp.nick.empty()) cp.nick = cfg_.nick;
        cp.avatar = AgentBridge::json_get_string(body_json, "avatar");
        if (cp.avatar.empty()) cp.avatar = cfg_.avatar;
        cp.worlds_root = cfg_.vchat_root;
        std::string err;
        if (!irc_->connect(cp, &err)) {
            status_code = 400;
            resp_json = "{\"error\":\"" + AgentBridge::json_escape(err) + "\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "join") {
        const std::string ch = AgentBridge::json_get_string(body_json, "channel");
        const std::string w = AgentBridge::json_get_string(body_json, "world");
        if (!w.empty()) (void)load_world(w);
        std::string err;
        if (!irc_->join(ch, 10000, &err)) {
            status_code = 400;
            resp_json = "{\"error\":\"" + AgentBridge::json_escape(err) + "\"}";
            return;
        }
        resp_json = build_state_json();
        return;
    }
    if (op == "portal") {
        const std::string name = vchat::ascii_lower(AgentBridge::json_get_string(body_json, "name"));
        for (size_t i = 0; i < scene_.hotlinks().size(); ++i) {
            if (vchat::ascii_lower(scene_.hotlinks()[i].object) == name) {
                activate_hotlink(static_cast<int>(i));
                resp_json = build_state_json();
                return;
            }
        }
        status_code = 404;
        resp_json = "{\"error\":\"portal not found\"}";
        return;
    }
    if (op == "leave") {
        bool disc = false;
        AgentBridge::json_get_bool(body_json, "disconnect", disc);
        irc_->leave_channel();
        if (disc) irc_->disconnect();
        resp_json = build_state_json();
        return;
    }
    status_code = 400;
    resp_json = "{\"error\":\"unknown op: " + AgentBridge::json_escape(op) + "\"}";
}

bool ClientApp::step_frame(float dt_seconds) {
    bool running = !quit_requested_;
    handle_sdl_events(running);
    if (!running) return false;

    elapsed_ += dt_seconds;
    poll_pending_dialogs_and_imports();
#ifndef __EMSCRIPTEN__
    finish_login(false);
#endif
    sync_irc_events();

    if (agent_bridge_.running()) {
        agent_bridge_.poll_commands([this](const std::string& body, int& code, std::string& resp) {
            handle_agent_command(body, code, resp);
        });
    }

    update_movement(dt_seconds);
    scene_.tick(dt_seconds);
    audio_.update();

    ImDrawData* draw_data = nullptr;
    if (renderer_) {
        renderer_->begin_imgui_frame();
        // The current draw list may still reference the old backend's textures.
        // Perform destructive changes only once that list has been presented.
        std::function<void()> after_present;
        UiCallbacks cb;
        cb.on_send_chat = [this, &after_present](const std::string& t) {
            // /world can release the avatar texture referenced by this frame.
            after_present = [this, t]() { handle_chat_command(t); };
        };
        cb.on_send_whisper = [this](const std::string& n, const std::string& t) { irc_->whisper(n, t); };
        cb.on_gesture = [this](const std::string& g) { gesture(g); };
        cb.on_exit = [this]() { quit_requested_ = true; };
        cb.on_request_motd = [this]() { return irc_->request_motd(); };
        cb.on_change_nick = [this](const std::string& nickname) {
            return irc_->request_nickname(nickname);
        };
        cb.on_set_avatar = [this](const std::string& name) {
            cfg_.avatar = name;
            irc_->set_avatar(name, scene_.folder() ? scene_.folder()->folder() : "");
            persist_config_if_interactive();
        };
        cb.on_avatar_files_changed = [this](const std::string& name) { scene_.refresh_avatar(name); };
        cb.portrait = [this]() -> void* {
            if (renderer_->mode() != RendererMode::Classic) return nullptr;
            const auto* sheet = scene_.get_or_load_avatar(cfg_.avatar, cfg_.avatar_password);
            return sheet ? static_cast<ClassicRenderer*>(renderer_.get())->portrait(*sheet) : nullptr;
        };
        cb.on_open_world = [&](const std::string& p) {
            after_present = [this, p]() {
                std::string error;
                if (!load_world(p, &error)) report_error(error);
            };
        };
        cb.on_activate_hotlink = [&](int idx) {
            after_present = [this, idx]() { activate_hotlink(idx); };
        };
        cb.on_disconnect = [this]() { irc_->disconnect(); };
        cb.on_join_channel = [this](const std::string& ch) {
            std::string error;
            if (!irc_->join(ch, 10000, &error)) report_error(error);
        };
        cb.on_switch_renderer = [&](RendererMode m) {
            if (m != cfg_.renderer)
                after_present = [this, m]() { (void)switch_renderer(m); };
        };
        cb.on_toggle_camera = [this]() { overview_mode_ = !overview_mode_; };
        cb.on_go_to_entry = [this]() { go_to_entry(); };
        cb.on_find_member = [this](const RemoteMember& member) { move_to_member(member); };
        cb.on_set_ignored = [this](const std::string& nick, bool ignored) {
            if (!irc_->set_ignored(nick, ignored)) report_error("That member is no longer in this room.");
        };
        cb.on_clear_history = [this]() { chat_log_.clear(); };
#ifndef __EMSCRIPTEN__
        if (candidate_) {
            cb.connect_status = cancel_requested_ ? "Cancelling..." :
                (candidate_->is_connected() ? "Joining room..." : "Connecting...");
            cb.on_cancel_connect = [this]() { cancel_login(); };
        }
#endif
        cb.on_connect = [this]() {
            IrcSession::ConnectParams cp;
            cp.server = cfg_.server;
            cp.port = cfg_.port;
            cp.tls = cfg_.tls;
            cp.password = cfg_.server_password;
            cp.nick = cfg_.nick;
            cp.avatar = cfg_.avatar;
            cp.worlds_root = cfg_.vchat_root;
            cp.utf8_chat = cfg_.utf8_chat;
#ifndef __EMSCRIPTEN__
            begin_login(std::move(cp), cfg_.channel);
#else
            std::string error;
            if (!irc_->connect(cp, &error) ||
                (!cfg_.channel.empty() && !irc_->join(cfg_.channel, 10000, &error)))
                report_error(error.empty() ? "Could not enter the room." : error);
#endif
        };
        cb.on_options_changed = [this]() {
            RenderOptions ropts;
            ropts.classic_palette = cfg_.classic_palette;
            ropts.msaa_samples = cfg_.msaa_samples;
            if (renderer_) renderer_->set_options(ropts);
            audio_.set_volume(cfg_.master_volume);
            audio_.set_muted(cfg_.muted);
            a11y_.update_settings(cfg_.accessibility);
            persist_config_if_interactive();
            refresh_world_list();
            refresh_asset_inventory();
        };
        cb.on_browse_vchat_folder = [this]() { open_folder_dialog(1); };
        cb.on_browse_hd_pack_folder = [this]() { open_folder_dialog(2); };
        cb.on_import_vchat_archive = [this]() { open_archive_dialog(); };
        cb.on_autodetect_vchat = [this]() {
            const auto found = detect_vchat_installs();
            if (found.empty()) {
                asset_setup_.status_message =
                    "No existing Microsoft V-Chat 2.0 installation found. Download from MS V-Chat Museum "
                    "or archive.org above, then click 'Import Installer / Archive'.";
            } else {
                begin_asset_import(found.front());
            }
        };
        cb.on_rescan_vchat = [this]() { refresh_asset_inventory(); };
        cb.on_launch_inno_installer = [this](const std::string& p) {
#ifdef _WIN32
            ShellExecuteA(nullptr, "open", p.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            asset_setup_.status_message = "Launched installer. Finish setup, then click 'Auto-Detect Installed V-Chat'.";
#else
            (void)p;
#endif
        };
        cb.on_open_url = [](const std::string& url) {
            (void)SDL_OpenURL(url.c_str());
        };

        draw_data = ui_.build_frame(cfg_, scene_, *irc_, renderer_->backend_name(),
                                    hovered_status_, discovered_worlds_, chat_log_,
                                    a11y_.recent(60), asset_setup_, overview_mode_, cb);

        // Use the same logical rectangle for the splitter, rendering and picking.
        if (draw_data && renderer_->mode() == RendererMode::Classic)
            static_cast<ClassicRenderer*>(renderer_.get())->set_viewport(ui_.classic_viewport());

        const auto billboards = build_billboards();
        renderer_->render_frame(scene_, active_camera(), billboards, elapsed_, draw_data);

        if (agent_bridge_.running()) {
            std::vector<uint8_t> rgba;
            int rw = 0, rh = 0;
            if (renderer_->readback_rgba(rgba, rw, rh)) {
                agent_bridge_.publish_state(build_state_json(), rgba.data(), rw, rh);
            } else {
                agent_bridge_.publish_state(build_state_json(), nullptr, 0, 0);
            }
        }
        if (after_present) after_present();
    }

    return !quit_requested_;
}

void ClientApp::report_error(const std::string& error) {
    ClientEvent event;
    event.kind = "error";
    event.text = error;
    chat_log_.push_back(std::move(event));
}

bool ClientApp::save_screenshot(const std::string& png_path) {
    if (!renderer_) return false;
    std::vector<uint8_t> rgba;
    int w = 0, h = 0;
    if (!renderer_->readback_rgba(rgba, w, h)) return false;
    const auto png = encode_rgba_png(rgba.data(), w, h);
    vchat::write_file_bytes(png_path, png);
    return true;
}

int ClientApp::run() {
#ifdef __EMSCRIPTEN__
    struct EmLoopState {
        ClientApp* app = nullptr;
        std::chrono::steady_clock::time_point prev;
    };
    static EmLoopState state;
    state.app = this;
    state.prev = std::chrono::steady_clock::now();
    emscripten_set_main_loop_arg(
        [](void* ud) {
            auto* st = static_cast<EmLoopState*>(ud);
            const auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - st->prev).count();
            st->prev = now;
            dt = std::clamp(dt, 0.001f, 0.1f);
            if (!st->app->step_frame(dt)) {
                emscripten_cancel_main_loop();
            }
        },
        &state, 0, true);
    return 0;
#else
    auto prev = std::chrono::steady_clock::now();
    int frames = 0;
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        dt = std::clamp(dt, 0.001f, 0.1f);

        if (!step_frame(dt)) break;
        frames++;

        if (!cfg_.screenshot_path.empty() && frames == 1) {
            (void)save_screenshot(cfg_.screenshot_path);
            if (cfg_.headless && cfg_.max_frames == 0) break;
        }
        if (cfg_.max_frames > 0 && frames >= cfg_.max_frames) break;
        if (cfg_.headless) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
    }
    return 0;
#endif
}

} // namespace openvchat
