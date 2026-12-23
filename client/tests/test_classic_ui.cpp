// OpenVChat SDL3 Client — the Classic window, used with a keyboard and a mouse as a person would, in SDL's
// in-memory video driver.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
//
//     test_classic_ui [<capture.png> <V-Chat folder> <world> <avatar> [local IRC port [--moving-peer]]]
//     test_classic_ui <capture.bmp> <V-Chat folder> --toolbar
//
// With OPENVCHAT_TEST_DIALOG_DIR it saves pictures of the dialogs there. test_classic_chat.py gives it a
// server and someone to talk to.
#include "client_app.hpp"
#include "classic_layout.hpp"
#include "custom_avatars.hpp"
#include <imgui.h>

#include <cstdio>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace openvchat;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n%s\n", __LINE__, #expr, SDL_GetError()); return 1; } } while (0)

int main(int argc, char** argv) {
    CHECK(SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_RENDER_DRIVER, "software", SDL_HINT_OVERRIDE));
    CHECK(SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE));
    ClientConfig cfg;
    // The dummy display still drives real interactive callbacks, including
    // configuration saves. Never let them fall back to the user's profile.
    namespace fs = std::filesystem;
    const auto scratch = fs::temp_directory_path() / ("openvchat-classic-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    CHECK(fs::create_directory(scratch));
    struct TestProfile {
        fs::path dir;
        ~TestProfile() {
            std::error_code ignored;
            fs::remove(dir / "openvchat.ini", ignored);
            fs::remove(dir / "openvchat.layout.ini", ignored);
            for (const char* name : {"Jetty.png", "Large.png", "Broken.png", "Portrait.png",
                                     "Custom Avatars/Jetty.png", "Custom Avatars/Other.png", "Custom Avatars/Removed/1/Jetty.png",
                                     "Custom Avatars/Removed/1", "Custom Avatars/Removed", "Custom Avatars"})
                fs::remove(dir / name, ignored);
            fs::remove(dir, ignored);
        }
    } profile{scratch};
    cfg.config_path = (scratch / "openvchat.ini").string();
    cfg.width = 884;
    cfg.height = 681;
    if (std::getenv("OPENVCHAT_TEST_SCALE")) {
        cfg.accessibility.ui_scale = 1.5f;
        cfg.width = 1326;
        cfg.height = 1022;
    }
    const float scale = cfg.accessibility.ui_scale;
    cfg.accessibility.high_contrast = std::getenv("OPENVCHAT_TEST_HIGH_CONTRAST") != nullptr;
    cfg.muted = true;
    cfg.renderer = RendererMode::Classic;
    // Keep the first-run wizard from covering the controls under test.
    cfg.vchat_root = "nonexistent-ui-fixture";
    if (argc > 2) cfg.vchat_root = argv[2];
    if (const char* bins=std::getenv("OPENVCHAT_TEST_BINARIES"))
        cfg.vchat_binaries_dir=bins;
    const bool toolbar_only=argc==4 && std::string(argv[3])=="--toolbar";
    if (argc > 3 && !toolbar_only) cfg.initial_world = argv[3];
    if (argc > 4) cfg.avatar = argv[4];
    if (argc > 5) {
        cfg.server = "127.0.0.1";
        cfg.port = std::atoi(argv[5]);
        cfg.nick = "OpenVChat";
    }
    ClientApp app;
    std::string error;
    if (!app.init(cfg, &error)) { std::fprintf(stderr,"%s\n",error.c_str()); return 1; }
    for (int i=0;i<4;++i) CHECK(app.step_frame());
    int n=0;
    auto** windows = SDL_GetWindows(&n);
    CHECK(n == 1 && windows);
    auto* window=windows[0];
    SDL_free(windows);
    auto* renderer=SDL_GetRenderer(window);
    CHECK(renderer);
    if (toolbar_only) {
        // Exercise the real first frame and path selection, with no world or IRC dependency.
        const auto bar=ClassicLayout::measure(cfg.width,cfg.height,scale).toolbar;
        SDL_Rect region{bar.x,bar.y,bar.w,bar.h};
        auto* pixels=SDL_RenderReadPixels(renderer,&region);
        CHECK(pixels);
        CHECK(SDL_SaveBMP(pixels,argv[1]));
        SDL_DestroySurface(pixels);
        app.shutdown();
        return 0;
    }
    auto capture_dialog=[&](const char* filename) {
        const char* dir=std::getenv("OPENVCHAT_TEST_DIALOG_DIR");
        if (!dir) return true;
        std::error_code ec;
        fs::create_directories(dir,ec);
        // Switching between Modern and Classic replaces the SDL renderer.
        auto* frame=SDL_RenderReadPixels(SDL_GetRenderer(window),nullptr);
        if (!frame) return false;
        auto* pixels=SDL_ConvertSurface(frame,SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(frame);
        if (!pixels) return false;
        auto png=encode_rgba_png(static_cast<const uint8_t*>(pixels->pixels),pixels->w,pixels->h);
        SDL_DestroySurface(pixels);
        return SDL_SaveFile((std::filesystem::path(dir)/filename).string().c_str(),png.data(),png.size());
    };
    auto key = [&](SDL_Scancode sc, bool ctrl=false, bool alt=false, bool shift=false) {
        SDL_Event ev{};
        ev.key.windowID = SDL_GetWindowID(window);
        ev.key.scancode = sc;
        ev.key.key = SDL_GetKeyFromScancode(sc,SDL_KMOD_NONE,false);
        ev.key.mod = ctrl ? SDL_KMOD_LCTRL : alt ? SDL_KMOD_LALT : shift ? SDL_KMOD_LSHIFT : SDL_KMOD_NONE;
        ev.type = SDL_EVENT_KEY_DOWN;
        ev.key.down = true;
        if (!SDL_PushEvent(&ev) || !app.step_frame()) return false;
        ev.type = SDL_EVENT_KEY_UP;
        ev.key.mod = SDL_KMOD_NONE;
        ev.key.down = false;
        return SDL_PushEvent(&ev) && app.step_frame() && app.step_frame();
    };
    auto text = [&](const char* draft) {
        SDL_Event ev{};
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.windowID = SDL_GetWindowID(window);
        ev.text.text = draft;
        return SDL_PushEvent(&ev) && app.step_frame();
    };
    // Servers answer in their own time, while the window goes on.
    auto wait_for = [&](auto ready) {
        const auto deadline=SDL_GetTicks()+12000;
        while (SDL_GetTicks()<deadline) {
            if (!app.step_frame()) return false;
            if (ready()) return true;
            SDL_Delay(5);
        }
        return false;
    };
    auto in_room = [&](const std::string& name) {
        return wait_for([&] { return app.irc().is_joined() && !app.irc().is_joining() && app.irc().channel()==name; }) &&
               app.step_frame();
    };
    auto click = [&](int x, int y) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(float(x),float(y));
        if (!app.step_frame()) return false;
        io.AddMouseButtonEvent(0,true);
        if (!app.step_frame()) return false;
        io.AddMouseButtonEvent(0,false);
        return app.step_frame() && app.step_frame() && app.step_frame();
    };
    if (cfg.accessibility.high_contrast) {
        const int y=ClassicLayout::measure(cfg.width,cfg.height,scale).toolbar.y+int(14*scale);
        CHECK(capture_dialog("Toolbar.png"));
        CHECK(click(int(314*scale),y));
        CHECK(capture_dialog("Context-start.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        ImGui::GetIO().AddMousePosEvent(-1,-1);
        CHECK(app.step_frame());
        CHECK(key(SDL_SCANCODE_RETURN) && ImGui::GetIO().WantTextInput);
        CHECK(key(SDL_SCANCODE_ESCAPE));
    }
    if (argc==1) {
        const auto source=scratch/"Jetty.png";
        const auto dir=custom::library(cfg.config_path);
        CHECK(!custom::public_name("Default.png") && !custom::public_name("NUL.PNG"));
        CHECK(!custom::public_name("../Jetty.png") && !custom::public_name("Other\\Jetty.png"));
        CHECK(custom::public_name("Чайка 🖤.png") && !custom::public_name("\xCF\xF0.png"));
        auto rejected=[&](const fs::path& p) {
            try { (void)custom::read(p); }
            catch (const vchat::FormatError&) { return true; }
            return false;
        };
        vchat::png8::IndexedImage strip;
        strip.width=128;
        strip.height=2560;
        strip.palette={{0,255,0},{28,93,188},{246,161,26}};
        strip.pixels.resize(128*2560,0);
        for (int y=0;y<2560;++y) for (int x=0;x<128;++x) {
            const int u=x-64, v=y%128-64;
            if (u*u+v*v<42*42) strip.pixels[y*128+x]=uint8_t(1+((y/128)%2));
        }
        auto data=vchat::png8::write(strip);
        auto write=[&](const fs::path& path,const std::vector<uint8_t>& bytes) {
            return SDL_SaveFile(path.u8string().c_str(),bytes.data(),bytes.size());
        };
        CHECK(write(source,data));
        CHECK(write(scratch/"Large.png",std::vector<uint8_t>(512*1024+1)));
        CHECK(rejected(scratch/"Large.png"));
        CHECK(write(scratch/"Broken.png",{0,1,2,3}) && rejected(scratch/"Broken.png"));
        CHECK(write(scratch/"Portrait.png",vchat::png8::write(strip.crop(0,0,128,128))));
        CHECK(rejected(scratch/"Portrait.png") && rejected(scratch/"Missing.png"));
        const auto fallback=app.scene().get_or_load_avatar("Jetty.png")->key;
        auto custom_menu=[&]() {
            return key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_U);
        };
        CHECK(custom_menu() && capture_dialog("Custom-menu.png") && key(SDL_SCANCODE_I));
        CHECK(text(("\""+source.u8string()+"\"").c_str()));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(capture_dialog("Custom-preview.png"));
        CHECK(!fs::exists(dir/"Jetty.png") && app.config().avatar==cfg.avatar);
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(app.config().avatar=="Jetty.png" && app.irc().avatar_file()=="Jetty.png");
        CHECK(custom::read(dir/"Jetty.png").bytes==data);
        CHECK(custom::find(dir,"jetty.PNG")==dir/"Jetty.png");
        CHECK(capture_dialog("Custom-installed.png"));
        const auto* installed=app.scene().get_or_load_avatar("Jetty.png");
        CHECK(installed->key!=fallback && installed->texture.rgba==strip.to_rgba(std::nullopt,vchat::avatar::kTransparent));
        ClientConfig reopened;
        CHECK(reopened.load_ini(cfg.config_path) && reopened.avatar=="Jetty.png");
        WorldScene fresh;
        fresh.set_avatar_profile(cfg.config_path);
        CHECK(fresh.get_or_load_avatar("JETTY.PNG")->texture.rgba==installed->texture.rgba);
        CHECK(!fresh.preview_avatar("Missing.png"));
        const auto actual=fresh.preview_avatar("JETTY.PNG");
        CHECK(actual && actual->texture.rgba==installed->texture.rgba);
        const auto other=dir/"Other.png";
        CHECK(write(other,data));
        auto open_chooser=[&]() { return key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_A); };
        CHECK(open_chooser() && capture_dialog("Chooser-custom.png"));
        CHECK(text("NoSuchAvatar") && key(SDL_SCANCODE_RETURN) && capture_dialog("Chooser-empty.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(app.config().avatar=="Jetty.png" && reopened.load_ini(cfg.config_path) && reopened.avatar=="Jetty.png");
        CHECK(open_chooser() && text("other"));
        strip.palette[1]={230,110,26};
        CHECK(write(other,vchat::png8::write(strip)));
        strip.palette[1]={28,93,188};
        CHECK(key(SDL_SCANCODE_RETURN) && app.config().avatar=="Jetty.png");
        CHECK(capture_dialog("Chooser-changed.png") && key(SDL_SCANCODE_ESCAPE));
        CHECK(open_chooser() && text("other") && fs::remove(other));
        CHECK(key(SDL_SCANCODE_RETURN) && app.config().avatar=="Jetty.png");
        CHECK(capture_dialog("Chooser-removed.png") && key(SDL_SCANCODE_ESCAPE));
        CHECK(!fresh.preview_avatar("Other.png"));
        std::puts("Select Avatar: filter, cancel, missing and replaced files preserved active avatar.");
        auto drop=[&](const fs::path& png) {
            SDL_Event ev{};
            std::string file=png.u8string();
            ev.type=SDL_EVENT_DROP_FILE;
            ev.drop.windowID=SDL_GetWindowID(window);
            ev.drop.data=file.c_str();
            return SDL_PushEvent(&ev) && app.step_frame() && app.step_frame();
        };
        CHECK(drop(source) && capture_dialog("Custom-duplicate.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE) && drop(scratch/"Large.png") && capture_dialog("Custom-size.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE) && custom::read(dir/"Jetty.png").bytes==data);
        CHECK(custom_menu() && key(SDL_SCANCODE_R));
        CHECK(key(SDL_SCANCODE_RETURN) && key(SDL_SCANCODE_RETURN));
        CHECK(capture_dialog("Custom-remove.png"));
        // Combo, Previous, Next, Remove Copy. Inspect the back before removal.
        CHECK(key(SDL_SCANCODE_TAB) && key(SDL_SCANCODE_TAB) && key(SDL_SCANCODE_RETURN));
        CHECK(capture_dialog("Custom-back.png"));
        CHECK(key(SDL_SCANCODE_TAB) && key(SDL_SCANCODE_RETURN));
        CHECK(!fs::exists(dir/"Jetty.png") && custom::read(source).bytes==data);
        CHECK(custom::read(dir/"Removed"/"1"/"Jetty.png").bytes==data);
        CHECK(app.config().avatar=="Default.png" && app.irc().avatar_file()=="Default.png");
        CHECK(reopened.load_ini(cfg.config_path) && reopened.avatar=="Default.png");
        CHECK(app.scene().get_or_load_avatar("Jetty.png")->texture.rgba!=strip.to_rgba(std::nullopt,vchat::avatar::kTransparent));
        std::puts("Custom avatar input, preview, installation, reload, duplicate, limit and recovery passed.");
    }
    CHECK(key(SDL_SCANCODE_RETURN));
    CHECK(ImGui::GetIO().WantTextInput);
    CHECK(IrcSession::valid_nickname("Inlet-2"));
    CHECK(IrcSession::valid_nickname("Андрей"));
    CHECK(!IrcSession::valid_nickname(""));
    CHECK(!IrcSession::valid_nickname("house boat"));
    CHECK(!IrcSession::valid_nickname("#house"));
    CHECK(!IrcSession::valid_nickname(std::string(61,'x')));
    if (argc>5) {
        CHECK(in_room(cfg.channel));
        CHECK(app.irc().join("v-chatlobby", 100));
        CHECK(app.irc().is_joined());
        SDL_Event ev{};
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.windowID = SDL_GetWindowID(window);
        ev.text.text = "Hello from the Classic window!";
        CHECK(SDL_PushEvent(&ev) && app.step_frame());
        CHECK(key(SDL_SCANCODE_RETURN));
        bool found = false;
        for (const auto& e:app.irc().events_since(0))
            if (e.kind=="said" && e.text==ev.text.text) found = true;
        CHECK(found);
    }
    CHECK(key(SDL_SCANCODE_ESCAPE));
    CHECK(!ImGui::GetIO().WantTextInput);
    CHECK(key(SDL_SCANCODE_1));
    if (argc>5) {
        bool waved=false;
        for (const auto& e:app.irc().events_since(0))
            if (e.kind=="gesture" && e.who==cfg.nick && e.gesture=="waves") waved=true;
        CHECK(waved);
    }
    const auto layout=ClassicLayout::measure(cfg.width,cfg.height,scale);
    if (scale==1.f) {
        CHECK(layout.transcript.y==57 && layout.transcript.h==97);
        CHECK(layout.world.x==5 && layout.world.y==160);
        CHECK(layout.world.w==658 && layout.world.h==462);
    } else {
        CHECK(layout.scale==1.5f && layout.world.y==240);
        CHECK(layout.world.w==986 && layout.world.h==693);
        CHECK(layout.toolbar.h>40 && layout.members.w>300);
    }
    CHECK(!layout.world.contains(layout.members.x,layout.members.y));
    CHECK(!layout.world.contains(layout.compose.x,layout.compose.y));
    CHECK(layout.world.contains(250,300));
    // Include stock's non-client menu in the comparison. The RichEdit stays
    // 78px high in all three .220 captures, while the scene absorbs resizes.
    for (auto size : {std::pair{640,480},std::pair{884,681},std::pair{1326,1022}}) {
        const auto original=ClassicLayout::measure(size.first,size.second,1.f,0,true);
        CHECK(original.transcript.y==54 && original.transcript.h==78);
        CHECK(original.world.x==4 && original.world.y==139 && original.world.h==size.second-197);
        CHECK(original.world.w==size.first*3/4-4);
        CHECK(original.compose.y==size.second-51);
        CHECK(original.divider().y==132 && original.divider().h==7);
    }
    const auto compact=ClassicLayout::measure(1326,1022,1.5f,0,true);
    CHECK(compact.world.y==209 && compact.transcript.h==117);
    CHECK(ClassicLayout::measure(540,360,2.f,600).world.h>=140);
    // The 884px Wine capture uses a 7px fixed-width fallback. The old 169px
    // field clipped "Conversation". Preserve the stock split for narrower text.
    const auto stock=ClassicLayout::measure(884,681,1.f);
    const auto fixed=[](const std::string& text) { return 7*text.size(); };
    const auto wide=stock.member_field(3,fixed);
    CHECK(wide.text=="3 Members in Conversation");
    CHECK(wide.right==872 && wide.right-wide.left>=int(fixed(wide.text))+6);
    const auto normal=stock.member_field(1,[](const std::string&) { return 148; });
    CHECK(normal.text=="1 Member in Conversation" && normal.left==703);
    CHECK(stock.member_field(0,fixed).text=="Not connected");
    const auto narrow=ClassicLayout::measure(540,360,1.f).member_field(12345678,fixed);
    CHECK(narrow.text=="12345678 Members" && narrow.left>=318);
    if (argc>5) {
        // Neighbor sorts before our own nickname in the Classic roster. This
        // exercises the actual composer switch, including its focus handoff.
        CHECK(click(layout.members.x+42,layout.members.y+int(8*scale)));
        CHECK(ImGui::GetIO().WantTextInput);
        SDL_Event ev{};
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.windowID = SDL_GetWindowID(window);
        ev.text.text = "Just for Neighbor";
        CHECK(SDL_PushEvent(&ev) && app.step_frame());
        CHECK(key(SDL_SCANCODE_RETURN));
        bool whispered = false;
        for (const auto& e:app.irc().events_since(0)) {
            if (e.text!=ev.text.text) continue;
            CHECK(e.kind=="whispered" && e.to=="Neighbor");
            whispered=true;
        }
        CHECK(whispered);
        CHECK(click(layout.members.x+42,layout.members.y+int(25*scale)));
        ImGui::GetIO().AddMousePosEvent(-1,-1);
        CHECK(app.step_frame());
    }
    std::vector<uint8_t> rgba;
    int w=0,h=0;
    CHECK(app.renderer()->readback_rgba(rgba,w,h));
    CHECK(w==layout.world.w && h==layout.world.h);
    auto* frame = SDL_RenderReadPixels(renderer,nullptr);
    CHECK(frame && frame->w==cfg.width && frame->h==cfg.height);
    auto* pixels=SDL_ConvertSurface(frame,SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(frame);
    CHECK(pixels);
    if (argc>1) {
        CHECK(pixels->pitch==pixels->w*4);
        auto png=encode_rgba_png(static_cast<const uint8_t*>(pixels->pixels),pixels->w,pixels->h);
        CHECK(SDL_SaveFile(argv[1],png.data(),png.size()));
    }
    // With a real world the setup dialog is closed. Check chrome and 3D placement.
    if (app.scene().loaded()) {
        Uint8 r,g,b,a;
        CHECK(SDL_ReadSurfacePixel(pixels,layout.members.x+10,300,&r,&g,&b,&a));
        CHECK(cfg.accessibility.high_contrast ? (r==0 && g==0 && b==0) : (r==255 && g==255 && b==255));
        CHECK(SDL_ReadSurfacePixel(pixels,layout.world.x+10,layout.world.y+10,&r,&g,&b,&a));
        CHECK(r==rgba[4*(10*w+10)] && g==rgba[4*(10*w+10)+1] && b==rgba[4*(10*w+10)+2]);
    }
    SDL_DestroySurface(pixels);
    // Run after the capture so additional test messages never alter the reference frame.
    if (app.scene().loaded()) {
        const auto entry=app.scene().folder()->entry_viewpoint();
        CHECK(key(SDL_SCANCODE_O,true));
        CHECK(app.camera().pitch<0);
        // Help owns keyboard navigation, including Ctrl shortcuts. Escape
        // closes it and immediately hands the keys back to the world.
        CHECK(key(SDL_SCANCODE_F1));
        CHECK(key(SDL_SCANCODE_G,true));
        CHECK(app.camera().pitch<0);
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(key(SDL_SCANCODE_G,true));
        const auto cam=app.camera();
        CHECK(cam.pitch==0 && cam.x==float(entry.x) && cam.y==float(entry.y) && cam.z==float(entry.z));
        CHECK(key(SDL_SCANCODE_O,true));
        CHECK(app.camera().pitch<0);
        CHECK(key(SDL_SCANCODE_V,false,true));
        CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(capture_dialog("View.png"));
        CHECK(key(SDL_SCANCODE_HOME));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(app.camera().pitch==0);
        // O&verview and &Go to Entry Point in V-Chat menu resource 128.
        CHECK(key(SDL_SCANCODE_V,false,true));
        CHECK(key(SDL_SCANCODE_V));
        CHECK(app.camera().pitch<0);
        CHECK(key(SDL_SCANCODE_V,false,true));
        CHECK(key(SDL_SCANCODE_G));
        CHECK(app.camera().pitch==0);
    }
    CHECK(key(SDL_SCANCODE_V,false,true));
    CHECK(key(SDL_SCANCODE_M));
    if (argc>5) {
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        const auto notice=app.irc().message_of_the_day();
        if (argc>6 && std::string(argv[6])=="--moving-peer") {
            CHECK(notice.state==MessageOfTheDay::State::Complete);
            CHECK(notice.lines==3 && !notice.truncated);
            CHECK(notice.text.find("Welcome to Inlet")!=std::string::npos);
            CHECK(notice.text.find("100%")!=std::string::npos);
        } else {
            CHECK(notice.state==MessageOfTheDay::State::Missing);
            CHECK(notice.text.empty() && !notice.footer.empty());
        }
        CHECK(capture_dialog("Notice.png"));
    } else {
        // No previous server message may be shown offline.
        CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(!app.irc().request_motd());
    }
    CHECK(key(SDL_SCANCODE_ESCAPE));
    if (argc>5) {
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(ImGui::GetIO().WantTextInput);
        SDL_Event ev{};
        ev.type = SDL_EVENT_TEXT_INPUT;
        ev.text.windowID = SDL_GetWindowID(window);
        ev.text.text = "/world Lobby";
        CHECK(SDL_PushEvent(&ev) && app.step_frame());
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(app.scene().loaded());
        CHECK(key(SDL_SCANCODE_ESCAPE));
        const auto start=app.irc().latest_event_seq();
        CHECK(key(SDL_SCANCODE_2,true));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(text("checks the entry"));
        CHECK(key(SDL_SCANCODE_E,true));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(text("out loud"));
        CHECK(key(SDL_SCANCODE_T,true));
        int smiles=0, actions=0, thoughts=0;
        for (const auto& e:app.irc().events_since(start)) {
            if (e.who!=cfg.nick) continue;
            if (e.kind=="gesture" && e.gesture=="smiles") ++smiles;
            if (e.kind=="action" && e.text=="checks the entry") ++actions;
            if (e.kind=="action" && e.text=="thinks out loud") ++thoughts;
            CHECK(e.kind!="said");
        }
        CHECK(smiles==1 && actions==1 && thoughts==1);
        CHECK(key(SDL_SCANCODE_A,false,true));
        CHECK(key(SDL_SCANCODE_G));
        CHECK(capture_dialog("Gestures.png"));
        CHECK(key(SDL_SCANCODE_H)); // S&hrug, not &Smile
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        int shrugs=0;
        for (const auto& e:app.irc().events_since(start))
            if (e.who==cfg.nick && e.kind=="gesture" && e.gesture=="shrugs") ++shrugs;
        CHECK(shrugs==1);
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(ImGui::GetIO().WantTextInput);

        // In .220 the four buttons are Say, Think, Emote, Whisper. Verify
        // their hit areas through actual delivery, including the shared edge.
        const int side=int(24*scale), first=layout.compose.x+layout.compose.w-4*side-int(std::round(5*scale));
        const int center=layout.compose.y+int(14*scale);
        const auto mouse_start=app.irc().latest_event_seq();
        CHECK(text("mouse thought"));
        CHECK(click(first+side,center));
        CHECK(text("mouse emote"));
        CHECK(click(first+2*side,center));
        CHECK(text("menu thought"));
        CHECK(key(SDL_SCANCODE_A,false,true));
        CHECK(key(SDL_SCANCODE_T));
        CHECK(click(first+4*side-1,center));
        CHECK(ImGui::GetIO().WantTextInput && text("neig"));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
        CHECK(text("mouse private"));
        // Asking about the send button with a live draft must never leak it.
        const auto drafts=app.irc().latest_event_seq();
        CHECK(click(int(314*scale),layout.toolbar.y+int(14*scale)));
        CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(click(first+3*side+2,center) && capture_dialog("Context-private.png"));
        CHECK(key(SDL_SCANCODE_W,true) && key(SDL_SCANCODE_ESCAPE));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        for(const auto& e:app.irc().events_since(drafts)) CHECK(e.text!="mouse private");
        CHECK(click(first+side+2,center)); // disabled while whispering
        CHECK(click(first+2*side+2,center));
        CHECK(click(first+3*side,center));
        int mouse_count=0;
        for (const auto& e:app.irc().events_since(mouse_start)) {
            if (e.text=="mouse private") {
                CHECK(e.kind=="whispered" && e.to=="Neighbor");
                ++mouse_count;
            } else if (e.who==cfg.nick) {
                CHECK(e.kind=="action");
                CHECK(e.text=="thinks mouse thought" || e.text=="mouse emote" || e.text=="thinks menu thought");
                ++mouse_count;
            }
        }
        CHECK(mouse_count==4);
        const int toolbar_y=layout.toolbar.y+int(14*scale);
        CHECK(click(int(74*scale),toolbar_y));
        CHECK(capture_dialog("Profile.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(key(SDL_SCANCODE_M,false,true));
        CHECK(key(SDL_SCANCODE_P));
        CHECK(capture_dialog("Profile-menu.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(click(int(50*scale),toolbar_y));
        CHECK(key(SDL_SCANCODE_M,false,true));
        CHECK(key(SDL_SCANCODE_S));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(click(first+side-1,center)); // Say returns to the room composer
        CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);

        // Start a whisper from the keyboard. Public shortcuts must never
        // repurpose the private draft, even while its input has focus.
        CHECK(key(SDL_SCANCODE_W,true));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(text("neig"));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
        CHECK(text("private draft"));
        CHECK(key(SDL_SCANCODE_T,true));
        CHECK(key(SDL_SCANCODE_E,true));
        CHECK(key(SDL_SCANCODE_W,true));
        int private_messages=0;
        for (const auto& e:app.irc().events_since(start)) {
            if (e.text.find("private draft")==std::string::npos) continue;
            CHECK(e.kind=="whispered" && e.to=="Neighbor" && e.text=="private draft");
            ++private_messages;
        }
        CHECK(private_messages==1);
        CHECK(app.step_frame());

        if (argc>6 && std::string(argv[6])=="--moving-peer") {
            // The Python peer starts walking only once the dialog has focus.
            CHECK(click(layout.compose.x+layout.compose.w-int(89*scale),layout.compose.y+int(14*scale)));
            CHECK(key(SDL_SCANCODE_F,true));
            CHECK(ImGui::GetIO().WantTextInput);
            CHECK(text("ne"));
            CHECK(app.irc().say("Ready to find"));
            CHECK(wait_for([&] {
                bool text_only=false, arrived=false;
                for (const auto& m:app.irc().members()) {
                    if (m.nick=="Needle" && !m.place) text_only=true;
                    if (m.nick=="Neighbor" && m.place && std::abs(m.place->x-5)<.01) arrived=true;
                }
                return text_only && arrived;
            }));
            CHECK(std::abs(app.camera().x)<.01);
            CHECK(app.step_frame() && capture_dialog("Find.png"));
            CHECK(key(SDL_SCANCODE_RETURN));
            const auto camera=app.camera();
            CHECK(std::abs(camera.x-3.5)<.01 && std::abs(camera.z+4)<.01);
            CHECK(std::abs(camera.yaw-1.570796)<.01 && camera.pitch==0);
            CHECK(wait_for([&] {
                for (const auto& e:app.irc().events_since(start))
                    if (e.kind=="said" && e.who=="Neighbor" && e.text=="Position confirmed") return true;
                return false;
            }));
            // Needle can receive whispers and sorts first. Select Neighbor
            // using just the keyboard and verify the actual recipient.
            CHECK(key(SDL_SCANCODE_W,true));
            CHECK(ImGui::GetIO().WantTextInput);
            CHECK(text("ne"));
            CHECK(key(SDL_SCANCODE_DOWN));
            CHECK(key(SDL_SCANCODE_RETURN));
            CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
            CHECK(text("Selected with Down"));
            CHECK(key(SDL_SCANCODE_RETURN));
            int sent=0;
            for (const auto& e:app.irc().events_since(start)) {
                if (e.text!="Selected with Down") continue;
                CHECK(e.kind=="whispered" && e.to=="Neighbor");
                ++sent;
            }
            CHECK(sent==1);

            // Only the selected member's new messages are ignored. Keep their
            // position current, other chat audible and the active draft private.
            CHECK(!app.irc().set_ignored(cfg.nick,true));
            CHECK(!app.irc().set_ignored("Missing",true));
            CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
            CHECK(text("Retained private text"));
            const auto ignored_start=app.irc().latest_event_seq();
            CHECK(click(int(98*scale),toolbar_y));
            CHECK(app.irc().say("Ignore enabled"));
            CHECK(wait_for([&] {
                bool moved=false,other=false;
                for (const auto& m:app.irc().members())
                    if (m.nick=="Neighbor" && m.ignored && m.place && std::abs(m.place->x-6)<.01) moved=true;
                for (const auto& e:app.irc().events_since(ignored_start))
                    if (e.who=="Needle" && e.text=="Other member visible") other=true;
                return moved && other;
            }));
            CHECK(app.step_frame() && capture_dialog("Ignored.png"));
            int renames=0;
            for (const auto& e:app.irc().events_since(ignored_start)) {
                if (e.who=="Neighbor" || e.who=="RenamedPeer") {
                    CHECK(e.kind=="renamed");
                    ++renames;
                }
            }
            CHECK(renames==2);
            for (const auto& m:app.irc().members()) {
                if (m.nick=="Neighbor") CHECK(m.last_gesture.empty() && !m.gesture_active);
                else CHECK(!m.ignored);
            }
            for (const auto& a:app.accessibility().recent(60)) CHECK(a.text.find("Muted")==std::string::npos);
            CHECK(key(SDL_SCANCODE_M,false,true));
            CHECK(capture_dialog("Ignore-menu.png"));
            CHECK(key(SDL_SCANCODE_I));
            CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
            for (const auto& m:app.irc().members()) CHECK(!m.ignored);
            CHECK(click(first+3*side,center));
            CHECK(wait_for([&] {
                for (const auto& e:app.irc().events_since(ignored_start))
                    if (e.kind=="whisper" && e.who=="Neighbor" && e.text=="Messages restored") return true;
                return false;
            }));
            for (const auto& e:app.irc().events_since(ignored_start)) {
                CHECK(e.text.find("Muted")==std::string::npos);
                if (e.text=="Retained private text") CHECK(e.kind=="whispered" && e.to=="Neighbor");
            }
            CHECK(app.irc().message_of_the_day().lines==3);
            CHECK(key(SDL_SCANCODE_V,false,true));
            CHECK(key(SDL_SCANCODE_M));
            CHECK(key(SDL_SCANCODE_RETURN)); // Refresh
            CHECK(wait_for([&] {
                const auto update=app.irc().message_of_the_day();
                return update.state==MessageOfTheDay::State::Complete && update.lines==1 &&
                       update.text.find("new notice")!=std::string::npos;
            }));
            CHECK(app.step_frame() && capture_dialog("Refreshed.png"));
            CHECK(key(SDL_SCANCODE_ESCAPE));
            CHECK(app.irc().set_ignored("nEiGhBoR",true));
        }

        // Invalid names stay in the dialog without parting the current room.
        CHECK(key(SDL_SCANCODE_R,true));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(capture_dialog("Enter-room.png"));
        CHECK(text("two rooms"));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(app.irc().channel()==cfg.channel && app.irc().is_joined());
        CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
        CHECK(capture_dialog("Invalid-room.png"));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        // Alt+R, E opens the same room dialog. Its name field starts empty.
        CHECK(key(SDL_SCANCODE_R,false,true));
        CHECK(key(SDL_SCANCODE_E));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(text("#ClassicTest"));
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(in_room("#ClassicTest"));
        CHECK(click(int(258*scale),layout.toolbar.y+int(16*scale)));
        CHECK(in_room(cfg.channel));
        for (const auto& m:app.irc().members()) CHECK(!m.ignored);
        CHECK(click(int(282*scale),layout.toolbar.y+int(16*scale)));
        CHECK(in_room("#ClassicTest"));
        // Arrow history previews a name. Cancel leaves the current room
        // unchanged. The OK button performs the actual join.
        auto dialog_click=[&](int dx,int dy) {
            return click(cfg.width/2+int(dx*scale),cfg.height/2+int(dy*scale));
        };
        CHECK(key(SDL_SCANCODE_R,true));
        CHECK(key(SDL_SCANCODE_UP));
        CHECK(dialog_click(52,109));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(app.irc().channel()=="#ClassicTest");
        CHECK(key(SDL_SCANCODE_R,true));
        CHECK(key(SDL_SCANCODE_DOWN));
        CHECK(key(SDL_SCANCODE_DOWN));
        CHECK(capture_dialog("Revisit.png"));
        CHECK(dialog_click(-52,109));
        CHECK(in_room(cfg.channel));
        CHECK(key(SDL_SCANCODE_R,false,true));
        CHECK(key(SDL_SCANCODE_B));
        CHECK(in_room("#ClassicTest"));
        CHECK(key(SDL_SCANCODE_R,false,true));
        CHECK(key(SDL_SCANCODE_F));
        CHECK(in_room(cfg.channel));
        CHECK(key(SDL_SCANCODE_R,true));
        CHECK(dialog_click(83,-9));
        CHECK(capture_dialog("Room-history.png"));
        CHECK(dialog_click(0,15));
        CHECK(app.step_frame() && ImGui::GetIO().WantTextInput);
        CHECK(dialog_click(52,109));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(app.irc().channel()==cfg.channel);
    }
    // Follow View > Font by letter from both a mouse and a keyboard.
    // Selecting a size closes both menus. Return to the original setting.
    CHECK(click(int(85*scale),int(10*scale)));
    CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    if (!app.scene().loaded()) {
        CHECK(key(SDL_SCANCODE_G)); // a disabled entry cannot be invoked
        CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    }
    CHECK(key(SDL_SCANCODE_F));
    CHECK(capture_dialog("Font.png"));
    CHECK(key(SDL_SCANCODE_L));
    CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    CHECK(key(SDL_SCANCODE_V,false,true));
    CHECK(key(SDL_SCANCODE_F));
    CHECK(capture_dialog("Large.png"));
    CHECK(key(SDL_SCANCODE_M));
    CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    CHECK(key(SDL_SCANCODE_H,false,true));
    CHECK(capture_dialog("Help.png"));
    CHECK(key(SDL_SCANCODE_A));
    CHECK(capture_dialog("About.png"));
    CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    CHECK(key(SDL_SCANCODE_R,false,true)); // About owns keyboard focus
    CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    CHECK(key(SDL_SCANCODE_ESCAPE));
    CHECK(SDL_SetWindowSize(window,640,480));
    CHECK(app.step_frame() && app.step_frame());
    CHECK(app.renderer()->readback_rgba(rgba,w,h));
    CHECK(w==ClassicLayout::measure(640,480,scale).world.w);
    // All seven menu headings must open at the smaller window size.
    for (auto sc:{SDL_SCANCODE_F,SDL_SCANCODE_E,SDL_SCANCODE_V,SDL_SCANCODE_R,
                  SDL_SCANCODE_A,SDL_SCANCODE_M,SDL_SCANCODE_H}) {
        CHECK(key(sc,false,true));
        CHECK(ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
        CHECK(key(SDL_SCANCODE_ESCAPE));
        CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    }
    CHECK(key(SDL_SCANCODE_R,true));
    CHECK(ImGui::GetIO().WantTextInput);
    CHECK(capture_dialog(argc>5 ? "Room-640.png" : "Connect-640.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE));
    CHECK(!ImGui::GetIO().WantTextInput);
    CHECK(key(SDL_SCANCODE_V,false,true));
    CHECK(key(SDL_SCANCODE_END));
    CHECK(key(SDL_SCANCODE_RETURN));
    CHECK(!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup));
    CHECK(capture_dialog("Options-640.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE));
    CHECK(app.switch_renderer(RendererMode::Modern));
    CHECK(app.step_frame());
    CHECK(app.switch_renderer(RendererMode::Classic));
    CHECK(app.step_frame());
    CHECK(app.renderer()->readback_rgba(rgba,w,h));
    CHECK(h==ClassicLayout::measure(640,480,scale).world.h);
    // Drag the real divider at each scale. The software renderer must track
    // the new boundary, even when the pointer travels outside the handle.
    CHECK(SDL_SetWindowSize(window,cfg.width,cfg.height));
    CHECK(app.step_frame() && app.step_frame());
    auto& io=ImGui::GetIO();
    const auto handle=layout.divider();
    const int x=handle.x+handle.w/2, y=handle.y+handle.h/2;
    io.AddMousePosEvent(float(x),float(y));
    CHECK(app.step_frame());
    io.AddMouseButtonEvent(0,true);
    CHECK(app.step_frame());
    io.AddMousePosEvent(float(x),float(y)+40*scale);
    CHECK(app.step_frame());
    io.AddMouseButtonEvent(0,false);
    CHECK(app.step_frame() && app.step_frame());
    CHECK(app.config().classic_transcript_height==137);
    CHECK(app.renderer()->readback_rgba(rgba,w,h));
    CHECK(h==layout.world.h-int(40*scale));
    CHECK(capture_dialog("Transcript-expanded.png"));
    // Each synthetic click renders five full software frames. The default
    // double-click timer can expire between them on a loaded test machine.
    const float double_click=io.MouseDoubleClickTime;
    io.MouseDoubleClickTime=5.f;
    CHECK(click(x,y+int(40*scale)));
    CHECK(click(x,y+int(40*scale)));
    io.MouseDoubleClickTime=double_click;
    CHECK(app.config().classic_transcript_height==0);
    CHECK(app.renderer()->readback_rgba(rgba,w,h));
    CHECK(h==layout.world.h);
    if (argc==1) {
        // Fill the offline transcript with distinct local diagnostics. Use
        // rendered text pixels, excluding the focus outline and scrollbar.
        const auto& pane=layout.transcript;
        auto history=[&]() {
            SDL_Rect area{pane.x+3,pane.y+3,pane.w-int(23*scale),pane.h-6};
            auto* pixels=SDL_RenderReadPixels(SDL_GetRenderer(window),&area);
            std::string data;
            if (pixels) {
                for (int row=0;row<pixels->h;++row)
                    data.append(static_cast<const char*>(pixels->pixels)+row*pixels->pitch,
                                pixels->w*SDL_BYTESPERPIXEL(pixels->format));
                SDL_DestroySurface(pixels);
            }
            return data;
        };
        CHECK(key(SDL_SCANCODE_RETURN));
        for (int i=0;i<16;++i) {
            CHECK(text(("/world nonexisting_test_room_"+std::to_string(i)).c_str()));
            CHECK(key(SDL_SCANCODE_RETURN));
        }
        CHECK(app.step_frame());
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(text("/world nonexisting_draft_preserved"));
        const auto recent=history();
        CHECK(!recent.empty());
        CHECK(key(SDL_SCANCODE_PAGEUP,true));
        const auto earlier=history();
        CHECK(earlier!=recent && ImGui::GetIO().WantTextInput);
        CHECK(key(SDL_SCANCODE_PAGEDOWN,true));
        CHECK(history()==recent);
        CHECK(key(SDL_SCANCODE_F6));
        CHECK(!ImGui::GetIO().WantTextInput);
        CHECK(key(SDL_SCANCODE_HOME,true));
        const auto oldest=history();
        CHECK(oldest!=earlier && oldest!=recent);
        CHECK(key(SDL_SCANCODE_DOWN));
        CHECK(history()!=oldest);
        CHECK(key(SDL_SCANCODE_UP));
        CHECK(history()==oldest);
        CHECK(key(SDL_SCANCODE_PAGEDOWN));
        CHECK(history()!=oldest);
        CHECK(key(SDL_SCANCODE_PAGEUP));
        CHECK(history()==oldest);
        CHECK(key(SDL_SCANCODE_END));
        CHECK(history()==recent);
        const int sx=pane.x+pane.w-int(8*scale),sy=pane.y+int(8*scale);
        // Drag from the lower end of the thumb all the way to the first row.
        io.AddMousePosEvent(float(sx),float(pane.y+pane.h-int(23*scale)));
        CHECK(app.step_frame());
        io.AddMouseButtonEvent(0,true);
        CHECK(app.step_frame());
        io.AddMousePosEvent(float(sx),float(sy));
        CHECK(app.step_frame());
        io.AddMouseButtonEvent(0,false);
        CHECK(app.step_frame() && history()==oldest);
        CHECK(key(SDL_SCANCODE_END) && history()==recent);
        CHECK(click(sx,sy));
        CHECK(history()!=recent);
        CHECK(click(sx,pane.y+pane.h-int(8*scale)));
        CHECK(history()==recent);
        io.AddMouseWheelEvent(0.f,1.f);
        CHECK(app.step_frame());
        CHECK(history()!=recent);
        CHECK(key(SDL_SCANCODE_END,true));
        CHECK(history()==recent);
        CHECK(key(SDL_SCANCODE_F6));
        CHECK(ImGui::GetIO().WantTextInput);
        CHECK(key(SDL_SCANCODE_PAGEUP,true));
        CHECK(history()==earlier);
        CHECK(key(SDL_SCANCODE_RETURN));
        CHECK(history()==earlier); // A new message must not steal our place.
        CHECK(key(SDL_SCANCODE_PAGEDOWN,true));
        CHECK(key(SDL_SCANCODE_PAGEDOWN,true));
        CHECK(history()!=recent && history()!=earlier);
    }
    CHECK(key(SDL_SCANCODE_A,false,true));
    CHECK(key(SDL_SCANCODE_P));
    CHECK(ImGui::GetIO().WantTextInput);
    CHECK(text("name with spaces"));
    CHECK(key(SDL_SCANCODE_RETURN));
    CHECK(capture_dialog("Invalid-name.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE));
    if (argc>5) {
        CHECK(app.irc().nick()==cfg.nick);
        if (argc==6) {
            // Browsing and trying gestures must not change any public state.
            CHECK(key(SDL_SCANCODE_A,false,true));
            CHECK(key(SDL_SCANCODE_P));
            CHECK(key(SDL_SCANCODE_TAB));
            CHECK(key(SDL_SCANCODE_RETURN));
            CHECK(capture_dialog("Select-avatar.png"));
            CHECK(text("dUgG") && capture_dialog("Chooser-filter.png"));
            CHECK(key(SDL_SCANCODE_1,true) && capture_dialog("Chooser-wave.png"));
            CHECK(app.config().avatar==cfg.avatar && app.irc().avatar_file()==cfg.avatar);
            CHECK(key(SDL_SCANCODE_ESCAPE));
            CHECK(app.config().avatar==cfg.avatar && app.irc().avatar_file()==cfg.avatar);
            CHECK(key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_A));
            // Click the first visible common avatar, preview the wave
            // with the mouse, then cancel without changing the room.
            CHECK(click(int(258*scale),int(278*scale)));
            CHECK(click(int(469*scale),int(229*scale)) && capture_dialog("Chooser-click.png"));
            CHECK(app.config().avatar==cfg.avatar);
            CHECK(click(int(317*scale),int(490*scale)));
            CHECK(app.config().avatar==cfg.avatar);
            CHECK(key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_A));
            CHECK(text("d") && key(SDL_SCANCODE_DOWN) && capture_dialog("Chooser-down.png"));
            CHECK(key(SDL_SCANCODE_ESCAPE));
            CHECK(key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_A));
            CHECK(text("dUggan") && key(SDL_SCANCODE_RETURN));
            CHECK(app.config().avatar=="Duggan.png" && app.irc().avatar_file()==app.config().avatar);
            CHECK(capture_dialog("Chooser-applied.png"));
            std::puts("Select Avatar: public choice changed only after Enter.");
        }
        const auto change_name=[&](const char* name) {
            return key(SDL_SCANCODE_A,false,true) && key(SDL_SCANCODE_P) &&
                   ImGui::GetIO().WantTextInput && text(name) &&
                   capture_dialog("Change-profile.png") && key(SDL_SCANCODE_RETURN);
        };
        const auto start=app.irc().latest_event_seq();
        CHECK(change_name("Neighbor"));
        CHECK(wait_for([&] {
            for (const auto& ev:app.irc().events_since(start)) if (ev.kind=="refused") return true;
            return false;
        }));
        CHECK(app.irc().nick()==cfg.nick);
        CHECK(app.step_frame() && capture_dialog("Name-taken.png"));
        CHECK(change_name("InletGuest"));
        CHECK(wait_for([&] { return app.irc().nick()=="InletGuest"; }) && app.irc().is_joined());
        CHECK(app.config().nick==cfg.nick);
        CHECK(app.irc().say("Profile confirmed"));
        CHECK(app.step_frame() && app.step_frame() && capture_dialog("Renamed.png"));
    }
    // Command 42819 describes its target, even if that target is disabled.
    // Selecting an active tool must not send, disconnect or start navigation.
    const int ty=layout.toolbar.y+int(14*scale);
    const bool connected=app.irc().is_joined();
    const auto start=app.irc().latest_event_seq();
    const auto popup=[] { return ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup); };
    CHECK(click(int(314*scale),ty) && popup() && capture_dialog("Context.png"));
    CHECK(click(int(176*scale),ty) && popup() && capture_dialog("Context-disabled.png"));
    CHECK(click(int(153*scale),ty) && popup() && capture_dialog("Context-disconnect.png"));
    CHECK(click(int(352*scale),ty) && popup() && capture_dialog("Context-wave.png"));
    CHECK(key(SDL_SCANCODE_1,true) && popup());
    CHECK(key(SDL_SCANCODE_LEFT) && popup() && capture_dialog("Context-left.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE) && !popup());
    CHECK(key(SDL_SCANCODE_RETURN) && ImGui::GetIO().WantTextInput && !popup());
    CHECK(key(SDL_SCANCODE_ESCAPE));
    CHECK(connected==app.irc().is_joined());
    for(const auto& event:app.irc().events_since(start)) CHECK(event.kind!="gesture");
    CHECK(key(SDL_SCANCODE_H,false,true) && key(SDL_SCANCODE_W) && popup());
    const int say=layout.compose.x+layout.compose.w-int(89*scale);
    CHECK(click(say,layout.compose.y+int(14*scale)) && popup());
    CHECK(capture_dialog("Context-say.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE) && !popup());
    CHECK(key(SDL_SCANCODE_F1,false,false,true) && popup());
    CHECK(key(SDL_SCANCODE_ESCAPE) && !popup());
    CHECK(key(SDL_SCANCODE_F1) && !popup() && capture_dialog("Topics.png"));
    CHECK(key(SDL_SCANCODE_ESCAPE) && !popup());
    std::puts("Context help via toolbar and menu: disabled, disconnect, gesture, keyboard, composer, Escape and F1 passed.");
    app.shutdown();
    return 0;
}
