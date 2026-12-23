// OpenVChat SDL3 Client — the Classic window. Reference: V-Chat 2.0.0.220,
// docs/images/vchat20-interop-duggan-wave.png. The icons are drawn here; where the user has the original
// program, its own toolbar pictures are read from there.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "ui_imgui.hpp"
#include "classic_layout.hpp"
#include "classic_art.hpp"
#include "custom_avatars.hpp"
#include "fonts.hpp"
#include "text.hpp"
#include "vchat/letters.hpp"

#ifdef OPENVCHAT_HAS_IMGUI
#include <imgui.h>
#include <imgui_internal.h> // SetNavCursorVisibleAfterMove
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace openvchat {

// The native save dialog can complete on a different thread, even after the
// client closes. Keep just this session's destination and snapshot alive.
struct ClassicHistoryFile {
    std::mutex lock;
    std::string path;
    std::string problem;            // for the chat; the dialog's thread may not show it
    bool pending = false;
};

struct CustomAvatarDialog {
    bool visible=true, removing=false, preview_drop=false;
    char source[2048]{};
    std::string selected, error;
    std::optional<custom::Sheet> preview;
    int pose=0;
};

struct AvatarChooser {
    struct Entry { int group; std::string name, key, words; };
    std::vector<Entry> entries;
    uint64_t generation=0;
    std::string root, selected, gesture;
    std::optional<AvatarSheet> preview;
    char filter[72]{};
    double start=0;
    bool changed=false;

    // Snapshot just the names when the dialog opens, with the same priority
    // and case-insensitive identity as the scene's avatar cache.
    AvatarChooser(const ClientConfig& cfg, const WorldScene& scene)
        : generation(scene.upload_generation()), root(cfg.vchat_root) {
        namespace fs=std::filesystem;
        std::unordered_set<std::string> seen;
        auto add=[&](int group,const std::string& name) {
            auto key=vchat::ascii_lower(name);
            if (seen.insert(key).second) entries.push_back({group,name,key,vchat::letters::lower(name)});
        };
        auto collect=[&](int group,const fs::path& dir) {
            std::error_code ec;
            for (fs::directory_iterator it(dir,ec),end; !ec && it!=end; it.increment(ec)) {
                const auto& path=it->path();
                if (vchat::ascii_lower(path.extension().u8string())==".png" && it->is_regular_file(ec))
                    add(group,path.filename().u8string());
            }
        };
        if (scene.folder()) collect(0,fs::path(scene.folder()->folder())/"Avatars");
        if (!root.empty()) collect(1,fs::path(root)/"Shared"/"Avatars");
        for (const auto& name:custom::names(custom::library(cfg.config_path)))
            if (!scene.has_builtin_avatar(name)) add(2,name);
        std::sort(entries.begin(),entries.end(),[](const Entry& a,const Entry& b) {
            return a.group==b.group ? a.key<b.key : a.group<b.group;
        });
    }
};

namespace {

namespace gui = ImGui;
// Without NoNav, walking with the arrow keys would also move from button to button, and Enter press one.
constexpr auto fixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                       ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
constexpr ImU32 ink = IM_COL32(10,10,20,255), paper = IM_COL32_WHITE;
constexpr ImU32 navy = IM_COL32(0,0,144,255), cyan = IM_COL32(0,172,175,255);
constexpr ImU32 red = IM_COL32(197,10,35,255), face = IM_COL32(240,240,240,255);
constexpr ImU32 shadow = IM_COL32(123,123,123,255);
constexpr const char* gestures[] = {"Wave","Smile","Flirt","Shrug","Sad","Angry","Silly"};
// Dear ImGui calls a Mac's Cmd key Ctrl, and the other way round. The commands are on the key that says Ctrl
// everywhere, because Cmd+W and Cmd+O mean something else there. Only editing text is on a Mac's Cmd.
bool on_a_mac() { return gui::GetIO().ConfigMacOSXBehaviors; }
ImGuiKey ctrl_key() { return on_a_mac() ? ImGuiMod_Super : ImGuiMod_Ctrl; }
bool ctrl_down() { return on_a_mac() ? gui::GetIO().KeySuper : gui::GetIO().KeyCtrl; }

constexpr const char* gesture_keys[] = {"Ctrl+1","Ctrl+2","Ctrl+3","Ctrl+4","Ctrl+5","Ctrl+6","Ctrl+7"};

ImVec2 pos(int x, int y) { return {float(x), float(y)}; }

ImFont* chat_font() { return fonts::face(fonts::Face::Chat); }

// A row to choose. Its words come from people, servers and files, so they may have anything in them, such
// as the "##" with which ImGui hides the rest.
bool row(const std::string& words, bool selected, ImGuiSelectableFlags flags=0) {
    const auto at=gui::GetCursorScreenPos();
    const bool hit=gui::Selectable("##row",selected,flags);
    gui::GetWindowDrawList()->AddText(at,gui::GetColorU32(ImGuiCol_Text),shown(words).c_str());
    return hit;
}

// The Classic renderer owns one portrait texture. Draw the candidate separately
// so inspecting a new file cannot release the portrait in this frame's draw list.
template<class Pixel>
void draw_avatar_preview(float size, Pixel sample) {
    const auto at=gui::GetCursorScreenPos();
    auto* draw=gui::GetWindowDrawList();
    draw->AddRectFilled(at,{at.x+size,at.y+size},IM_COL32(215,227,241,255));
    // Keep each painted pixel when the backend can split large draw lists.
    // On 16-bit backends without vertex offsets, reserve room for the rest
    // of the dialog even when no two neighbouring pixels match.
    const int samples=(sizeof(ImDrawIdx)>2 || draw->Flags & ImDrawListFlags_AllowVtxOffset) ? 128 : 96;
    auto point=[&](int x,int y) {
        return ImVec2(at.x+std::round(size*x/samples),at.y+std::round(size*y/samples));
    };
    for (int y=0;y<samples;++y) {
        auto pixel=[&](int x){return sample(x,y,samples);};
        for (int x=0;x<samples;) {
            const int start=x;
            const auto color=pixel(x++);
            while (x<samples && pixel(x)==color) ++x;
            if (color & IM_COL32_A_MASK) draw->AddRectFilled(point(start,y),point(x,y+1),color);
        }
    }
    gui::Dummy({size,size});
}

void panel(const char* id, Pane r, ImU32 fill) {
    gui::SetNextWindowPos(pos(r.x, r.y));
    gui::SetNextWindowSize(pos(r.w, r.h));
    gui::PushStyleColor(ImGuiCol_WindowBg, fill);
    gui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0));
    gui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    auto flags = fixed;
    if (std::string_view(id) == "##members") flags &= ~ImGuiWindowFlags_NoScrollbar;
    if (std::string_view(id) == "##conversation") flags |= ImGuiWindowFlags_NoScrollWithMouse;
    gui::Begin(id, nullptr, flags);
    gui::PopStyleVar(2);
    gui::PopStyleColor();
}

void bevel(ImDrawList* dl, Pane r, bool inset) {
    auto upper = inset ? shadow : paper, lower = inset ? paper : shadow;
    const int x = r.x, y = r.y, x2 = x+r.w-1, y2 = y+r.h-1;
    dl->AddRectFilled(pos(x,y),pos(x2,y+1),upper);
    dl->AddRectFilled(pos(x,y),pos(x+1,y2),upper);
    dl->AddRectFilled(pos(x,y2),pos(x2+1,y2+1),lower);
    dl->AddRectFilled(pos(x2,y),pos(x2+1,y2+1),lower);
    if (inset) {
        dl->AddRectFilled(pos(x+1,y+1),pos(x2,y+2),ink);
        dl->AddRectFilled(pos(x+1,y+1),pos(x+2,y2),ink);
    }
}

// Keep this order synchronized with the stock 129, 148 and 150 bitmap strips.
enum Icon { Save, Spectators, Profile, Ignore, Connect, Disconnect, CancelConnect,
            Door, Rooms, Back, Forward, Help, Say, Think, Action, Whisper, Wave };

// Draw on a 24-unit grid so the buttons also work at scaled UI sizes.
void glyph(ImDrawList* dl, int id, Pane r, bool disabled, bool compact) {
    static_assert(Help == 11 && Say == 12 && Wave == 16);
    if (draw_classic_art(dl, id, r, disabled, compact)) return;
    const float s = r.w / 24.f;
    auto p = [&](float x, float y) { return ImVec2(r.x + x*s, r.y + y*s); };
    const ImU32 pen = disabled ? shadow : ink, blue = disabled ? shadow : navy;
    const ImU32 yellow=disabled ? face : IM_COL32(249,228,72,255);
    auto line = [&](int x, int y, int u, int v, ImU32 c) {
        dl->AddLine(p(float(x),float(y)),p(float(u),float(v)),c,s);
    };
    auto box = [&](int x, int y, int u, int v, ImU32 c) {
        dl->AddRectFilled(p(float(x),float(y)),p(float(u),float(v)),c);
    };
    if (id >= Wave) {
        const int i = id - Wave;
        dl->AddCircleFilled(p(12,12),8*s,paper,20);
        dl->AddCircle(p(12,12),8*s,ink,20,s);
        for (int x : {8,14}) {
            if (i == 2) {
                dl->AddTriangleFilled(p(x-1.f,9),p(x+4.f,9),p(x+1.5f,13),red);
                box(x-1,8,x+1,10,red); box(x+2,8,x+4,10,red);
            } else {
                box(x,10,x+2,12,navy);
                if (i == 5) line(x-1, x == 8 ? 7 : 9,x+2,x == 8 ? 9 : 7,red);
            }
        }
        int mid = i == 4 || i == 5 ? 14 : 17;
        int edge = mid == 14 ? 16 : i == 3 ? 16 : 14;
        line(8,edge,11,mid,navy); line(11,mid,14,mid,navy); line(14,mid,16,edge,navy);
        if (i == 6) box(11,16,14,19,red);
        if (i == 0 || i == 3) {
            for (int k=0;k<3;++k) line(2+k*2,13,1+k*2,9-k,navy);
            line(2,13,5,16,navy); line(5,16,7,13,navy);
            if (i == 3) line(17,7,20,4,navy);
        }
        return;
    }
    switch (id) {
    case Save:
        box(5,5,19,19,pen); box(8,6,16,11,paper); box(13,6,15,10,pen);
        box(7,13,17,18,yellow); line(9,15,15,15,pen); break;
    case Spectators:
        dl->AddCircle(p(8,10),4*s,pen,12,s);
        dl->AddCircle(p(16,10),4*s,pen,12,s);
        line(4,10,6,6,blue); line(20,10,18,6,blue);
        line(5,16,19,16,pen); line(5,18,15,18,pen);
        break;
    case Profile:
        box(5,4,19,20,pen); box(6,5,18,19,paper);
        dl->AddCircleFilled(p(12,9),3*s,blue);
        line(8,14,16,14,pen); line(8,16,15,16,pen);
        break;
    case Ignore:
        dl->AddCircle(p(12,12),7*s,pen,16,s);
        line(7,7,17,17,disabled?pen:red);
        break;
    case CancelConnect:
        line(6,6,18,18,pen); line(6,18,18,6,pen);
        break;
    case Connect: case Disconnect:
        // Draw a plug and socket with separate pins, and a slash for disconnect.
        box(2,11,22,14,pen); box(5,7,10,18,pen); box(14,7,19,18,pen);
        box(6,8,9,17,disabled?face:cyan); box(15,8,18,17,disabled?face:cyan);
        box(10,11,14,14,face); box(10,9,13,11,blue); box(10,14,13,16,blue);
        if(id==Disconnect) dl->AddLine(p(5,20),p(19,4),disabled?pen:red,2*s);
        break;
    case Rooms:
        box(4,6,19,18,pen); box(5,7,18,17,yellow);
        box(8,7,17,17,paper); for(int y:{9,12,15})line(9,y,16,y,blue);
        break;
    case Door:
        box(8,4,18,20,pen); box(10,5,17,19,yellow);
        box(11,6,15,18,IM_COL32(129,98,13,255)); line(3,12,13,12,pen);
        dl->AddTriangleFilled(p(14,12),p(8,8),p(8,16),IM_COL32(0,137,45,255)); break;
    case Back:
        box(9,10,19,15,pen); box(9,11,18,14,disabled ? face : cyan);
        dl->AddTriangleFilled(p(4,12),p(11,6),p(11,19),pen);
        dl->AddTriangleFilled(p(5,12),p(10,8),p(10,17),disabled ? face : cyan); break;
    case Forward:
        box(5,10,15,15,pen); box(6,11,15,14,disabled ? face : cyan);
        dl->AddTriangleFilled(p(20,12),p(13,6),p(13,19),pen);
        dl->AddTriangleFilled(p(19,12),p(14,8),p(14,17),disabled ? face : cyan); break;
    case Help:
        dl->AddTriangleFilled(p(4,5),p(4,17),p(11,12),pen);
        dl->AddText(p(12,4),blue,"?"); break;
    case Think:
        dl->AddEllipse(p(13,9),{8*s,5*s},pen);
        dl->AddCircle(p(8,16),2*s,pen); dl->AddCircleFilled(p(5,20),s,pen); break;
    default:
        dl->AddEllipse(p(12,10),{7*s,5*s},pen);
        line(9,15,6,19,pen); line(6,19,13,15,pen);
        if (id==Action) dl->AddText(p(10,3),blue,"!");
        else if (id==Whisper) dl->AddCircle(p(12,10),2*s,blue);
        else { line(8,9,16,9,blue); line(8,11,15,11,blue); }
    }
}

// The compact toolbar has a one-pixel outline inside the hit box. A stroked
// ImGui rectangle straddles that box and paints into the neighboring button.
void compact_tool_face(ImDrawList* dl, Pane r, ImU32 fill) {
    constexpr auto edge = IM_COL32(41,121,255,255);
    const int x = r.x, y = r.y, right = x+r.w, bottom = y+r.h;
    dl->AddRectFilled(pos(x+1,y+1),pos(right-1,bottom-1),fill);
    for (int row : {y,bottom-1})
        dl->AddRectFilled(pos(x+3,row),pos(right-3,row+1),edge);
    for (int col : {x,right-1})
        dl->AddRectFilled(pos(col,y+2),pos(col+1,bottom-2),edge);

    // Coverage for a small rounded corner, mirrored over the chrome and fill.
    // Keep the rim one device pixel even when the icon and button grow.
    constexpr int coverage[2][3] = {{46,199,250},{211,95,5}};
    for (int j=0; j<2; ++j)
        for (int i=0; i<3; ++i)
            for (int row : {y+j,bottom-1-j})
                for (int col : {x+i,right-1-i})
                    dl->AddRectFilled(pos(col,row),pos(col+1,row+1),
                                      IM_COL32(41,121,255,coverage[j][i]));
}

bool tool(int icon, const char* tip, Pane r, bool enabled, bool down, bool contrast, bool compact=false) {
    gui::SetCursorScreenPos(pos(r.x,r.y));
    gui::PushID(icon);
    gui::BeginDisabled(!enabled);
    bool hit = gui::InvisibleButton("tool",pos(r.w,r.h), ImGuiButtonFlags_EnableNav);
    bool pressed = down || gui::IsItemActive();
    auto* dl = gui::GetWindowDrawList();
    const bool hover=gui::IsItemHovered() || gui::IsItemFocused();
    if (contrast) {
        // A black stroke on black chrome previously erased most of the plug,
        // Help pointer and message symbols. Keep disabled keys distinct.
        const ImU32 tile=!enabled ? IM_COL32(42,42,42,255) : pressed ? IM_COL32(255,212,45,255) :
                          hover ? IM_COL32(255,251,166,255) : paper;
        dl->AddRectFilled(pos(r.x+1,r.y+1),pos(r.x+r.w-1,r.y+r.h-1),tile);
    }
    if (!contrast && !compact) {
        // Classic Common Controls used a two-pixel raised edge on Windows.
        const auto edge=[&](int pad, ImU32 upper, ImU32 lower) {
            const int x=r.x+pad,y=r.y+pad,u=r.x+r.w-pad,v=r.y+r.h-pad;
            dl->AddRectFilled(pos(x,y),pos(u-1,y+1),upper);
            dl->AddRectFilled(pos(x,y),pos(x+1,v-1),upper);
            dl->AddRectFilled(pos(u-1,y),pos(u,v),lower);
            dl->AddRectFilled(pos(x,v-1),pos(u,v),lower);
        };
        constexpr auto dark=IM_COL32(105,105,105,255), mid=IM_COL32(160,160,160,255);
        constexpr auto light=IM_COL32(227,227,227,255);
        edge(0,pressed?dark:paper,pressed?paper:dark);
        edge(1,pressed?mid:light,pressed?light:mid);
        if (hover && enabled && !pressed)
            dl->AddRectFilled(pos(r.x+2,r.y+2),pos(r.x+r.w-2,r.y+r.h-2),IM_COL32(219,235,253,255));
    } else if (pressed || hover) {
        if (contrast) bevel(dl,r,pressed);
        else compact_tool_face(dl,r,pressed?paper:IM_COL32(224,236,255,255));
    }
    if (pressed) { ++r.x; ++r.y; }
    glyph(dl,icon,r,!enabled,compact);
    gui::EndDisabled();
    if (gui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
        gui::SetTooltip("%s",tip);
    gui::PopID();
    return hit;
}

// V-Chat 2.0 command 42819 is contextual help. A modal keeps even the first
// press off the underlying tool, composer or portal. Use the live bounds,
// including disabled buttons, rather than duplicating toolbar coordinates.
constexpr const char* context_title="What's This?";
struct HelpTarget {
    Pane bounds;
    std::string name;
    const char* description;
    bool enabled;
};

void explain_controls(const std::vector<HelpTarget>& targets, int& selected, bool contrast) {
    const int count=int(targets.size());
    if (selected>=count || gui::IsWindowAppearing()) selected=-1;
    const auto mouse=gui::GetMousePos();
    int hovered=-1;
    if (!gui::IsWindowHovered()) {
        for (int i=0;i<count;++i)
            if (targets[i].bounds.contains(mouse.x,mouse.y)) { hovered=i; break; }
    }
    if (hovered>=0) {
        gui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (gui::IsMouseClicked(ImGuiMouseButton_Left)) selected=hovered;
    }
    if (count) {
        if (gui::IsKeyPressed(ImGuiKey_RightArrow)) selected=(selected+1)%count;
        if (gui::IsKeyPressed(ImGuiKey_LeftArrow)) selected=selected<=0 ? count-1 : selected-1;
    }
    const int current=selected<0?hovered:selected;
    if (current>=0) {
        const auto& item=targets[current];
        const auto r=item.bounds;
        auto* draw=gui::GetForegroundDrawList();
        const auto outline=contrast ? IM_COL32(255,231,48,255) : IM_COL32(0,74,172,255);
        draw->AddRect(pos(r.x,r.y),pos(r.x+r.w,r.y+r.h),outline,0.f,0,2.f);
        gui::TextUnformatted(item.name.c_str());
        if (!item.enabled) {
            gui::SameLine();
            gui::TextUnformatted("(Unavailable)");
        }
        gui::Separator();
        gui::TextWrapped("%s",item.description);
    } else {
        gui::TextWrapped("Click a button, including a disabled one, to learn what it does. You can also select the room, conversation, member list or portrait.");
        gui::Spacing();
        gui::TextWrapped("Your choices here only show help. They won't send messages or change the room.");
    }
    gui::SetCursorPosY(std::max(gui::GetCursorPosY(), gui::GetWindowHeight()-gui::GetFrameHeightWithSpacing()-10.f));
    gui::Separator();
    const auto button_size=ImVec2(68*gui::GetStyle().FontScaleMain,0);
    if (gui::Button("Close",button_size) || gui::IsKeyPressed(ImGuiKey_Escape,false) ||
        gui::IsMouseClicked(ImGuiMouseButton_Right)) {
        gui::CloseCurrentPopup();
        // Don't reactivate the Help tool on the next Enter meant for chat.
        gui::SetWindowFocus(nullptr);
    }
    gui::SameLine();
    gui::TextUnformatted("Click another control or use Left / Right.");
}

// V-Chat menu resource 128 uses access letters within labels (O&verview,
// Cu&t, etc.). Prefer word initials ("Save History &As...") then lowercase.
// Measure the real label to respect proportional, fallback and enlarged fonts.
struct MenuCue {
    ImDrawList* draw = gui::GetWindowDrawList();
    ImVec2 start = gui::GetCursorScreenPos();
    ImVec2 end;
    ImU32 color;

    MenuCue(ImGuiKey key, const char* label, bool heading, bool enabled) {
        const auto& style=gui::GetStyle();
        const std::string_view text(label);
        auto i=text.find(char('A'+key-ImGuiKey_A));
        if (i==std::string_view::npos) i=text.find(char('a'+key-ImGuiKey_A));
        IM_ASSERT(i!=std::string_view::npos);
        if (i==std::string_view::npos) { draw=nullptr; return; }
        if (heading) {
            start.x+=std::floor(style.ItemSpacing.x*.5f);
            start.y+=style.FramePadding.y;
        }
        const float left=std::floor(start.x);
        start.x=left+gui::CalcTextSize(label,label+i).x;
        start.y=std::floor(start.y)+gui::GetFontBaked()->Ascent+1;
        end={left+gui::CalcTextSize(label,label+i+1).x,start.y+std::max(1.f,std::round(style.FontScaleMain))};
        color=gui::GetColorU32(ImGuiCol_Text,enabled ? 1.f : style.DisabledAlpha);
    }

    // BeginMenu may already have switched to the popup's draw list.
    void underline() const { if (draw) draw->AddRectFilled(start,end,color); }
};

bool submenu(ImGuiKey key, const char* label, bool heading=false, bool shortcuts=false) {
    const MenuCue cue(key,label,heading,true);
    if (heading ? (shortcuts && gui::IsKeyChordPressed(ImGuiMod_Alt | key))
                : (gui::IsWindowFocused() && gui::IsKeyChordPressed(key))) {
        // OpenPopup alone lets an idle mouse over a different heading
        // immediately steal the menu. Use the same keyboard handoff as
        // ImGui's own menu navigation until the next mouse movement/click.
        gui::SetNavCursorVisibleAfterMove();
        gui::OpenPopup(label);
    }
    const bool open=gui::BeginMenu(label);
    cue.underline();
    return open;
}

bool item(ImGuiKey key,const char* label,bool enabled=true,const char* shortcut=nullptr,bool checked=false) {
    const MenuCue cue(key,label,false,enabled);
    // A shortcut is part of the command text. ImGui normally draws it in
    // disabled gray, even over a selection. Actual disabled rows still fade.
    if (shortcut) gui::PushStyleColor(ImGuiCol_TextDisabled,gui::GetStyleColorVec4(ImGuiCol_Text));
    const bool hit=gui::MenuItem(label,shortcut,checked,enabled);
    if (shortcut) gui::PopStyleColor();
    cue.underline();
    if (hit) return true;
    if (!enabled || !gui::IsWindowFocused() || !gui::IsKeyChordPressed(key)) return false;
    gui::CloseCurrentPopup();
    return true;
}

// What happened as a sentence, in pieces that look different.
enum class Look { Plain, Name, Quiet, To, Arrival, Info, Error };
struct Piece { Look look; std::string text; };

std::vector<Piece> sentence(const ClientEvent& e) {
    if (e.kind=="said") return {{Look::Name,e.who},{Look::Plain," says \""+e.text+"\""}};
    if (e.kind=="whisper" || e.kind=="whispered")
        return {{Look::Name,e.who},{Look::Plain," whispers to "},{Look::To,e.to},{Look::Plain,": \""+e.text+"\""}};
    if (e.kind=="gesture") return {{Look::Quiet,e.who},{Look::Plain," "+e.gesture+"."}};
    if (e.kind=="action") return {{Look::Quiet,e.who},{Look::Plain," "+e.text}};
    if (e.kind=="error" || e.kind=="refused") return {{Look::Error,"--Error-- "+e.text}};
    if (e.kind=="arrived") return {{Look::Arrival,e.who+" has joined the conversation."}};
    if (e.kind=="left" && !e.who.empty()) return {{Look::Arrival,e.who+" has left the conversation."}};
    std::string words;
    if (e.kind=="joined") words="Entered "+e.channel+".";
    else if (e.kind=="appeared") words=e.who+" appeared.";
    else if (e.kind=="renamed") words=e.who+" is now called "+e.text+".";
    else if (e.kind=="disconnected") words="Disconnected: "+e.text;
    else if (e.kind=="left") words="You left."+(e.text.empty()?"":" "+e.text);
    else if (e.text.empty()) words=e.kind+" "+e.who+" "+e.channel;
    else words=(e.who.empty()?"":e.who+": ")+e.text;
    return {{Look::Info,"--Info-- "+words}};
}

std::string message(const ClientEvent& e) {
    std::string out;
    for (const auto& piece:sentence(e)) out+=piece.text;
    return out;
}

#ifndef __EMSCRIPTEN__
struct HistorySave {
    std::shared_ptr<ClassicHistoryFile> file;
    std::string text;
};

void SDLCALL save_log(void* userdata, const char* const* files, int) {
    std::unique_ptr<HistorySave> data(static_cast<HistorySave*>(userdata));
    const bool saved=files && files[0] && SDL_SaveFile(files[0],data->text.data(),data->text.size());
    const std::string problem=!files || (files[0] && !saved) ? SDL_GetError() : "";
    std::lock_guard<std::mutex> guard(data->file->lock);
    data->file->pending=false;
    data->file->problem=problem;
    if (saved) data->file->path=files[0];
}
#endif

} // namespace

// The chat as it is shown, kept so that emoji and broken letters are looked for only once.
struct ClassicLines {
    struct Line { uint64_t seq; std::vector<Piece> pieces; };
    std::deque<Line> lines;

    void update(const std::vector<ClientEvent>& log) {
        const uint64_t last=lines.empty()?0:lines.back().seq;
        for (const auto& e:log) {
            if (!lines.empty() && e.seq<=last) continue;
            lines.push_back({e.seq,sentence(e)});
            for (auto& piece:lines.back().pieces) piece.text=shown(piece.text);
        }
        while (lines.size()>log.size()) lines.pop_front();
    }
};

// Only commit a visit after the destination actually changes. A failed join or
// missing world must leave both the current location and Forward intact.
// `on_the_way`: the server has not answered yet.
void ClientUi::Visits::observe(const std::string& scope, const std::string& destination, bool on_the_way) {
    if (context != scope) {
        context = scope;
        destinations.clear();
        current = pending = -1;
    }
    if (destination.empty()) return;
    if (pending >= 0 && destinations[pending] == destination) {
        current = pending;
        pending = -1;
        return;
    }
    if (current >= 0 && destinations[current] == destination) {
        if (!on_the_way) pending = -1;
        return;
    }
    pending = -1;
    destinations.resize(current + 1);
    destinations.push_back(destination);
    if (destinations.size() > 32) destinations.erase(destinations.begin());
    current = int(destinations.size()) - 1;
}

void ClientUi::preview_gesture(const std::string& name) {
    if (!initialized_ || headless_) return;
    preview_name_ = name;
    preview_start_ = gui::GetTime();
}

void ClientUi::dialog_focus(bool& visible) {
    if (!classic_style_) return;
    if (gui::IsWindowAppearing()) gui::SetNavCursorVisible(true);      // so that Enter presses what is marked
    if (!gui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) return;
    if (gui::IsKeyPressed(ImGuiKey_Escape,false) && !gui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)) {
        if (rebinding_slot_>=0) rebinding_slot_=-1;
        else visible=false;
    }
    classic_dialog_active_=visible;
}

void ClientUi::dialog_size(float width, float height) {
    const auto size=gui::GetIO().DisplaySize;
    const float scale=gui::GetStyle().FontScaleMain;
    const ImVec2 limit{std::max(1.f,size.x-8),std::max(1.f,size.y-28*scale)};
    gui::SetNextWindowSizeConstraints({0,0},limit);
    gui::SetNextWindowSize({std::min(width*scale,limit.x),std::min(height*scale,limit.y)},ImGuiCond_Appearing);
    gui::SetNextWindowPos({size.x*.5f,size.y*.5f},ImGuiCond_Appearing,{.5f,.5f});
}

void ClientUi::offer_custom_avatar(const char* path) {
    auto dialog=std::make_shared<CustomAvatarDialog>();
    if (path) {
        if (SDL_strlcpy(dialog->source,path,sizeof(dialog->source))>=sizeof(dialog->source)) {
            dialog->source[0]=0;
            dialog->error="The file path is too long. Move your PNG to a shorter local path.";
        } else dialog->preview_drop=true;
    }
    show_avatar_=false;
    custom_avatar_=std::move(dialog);
}

void ClientUi::select_avatar_dialog(ClientConfig& cfg, const WorldScene& scene, const UiCallbacks& cb) {
    const bool refresh=!chooser_ || chooser_->generation!=scene.upload_generation() || chooser_->root!=cfg.vchat_root;
    if (refresh) chooser_=std::make_shared<AvatarChooser>(cfg,scene);
    auto& d=*chooser_;
    const float scale=gui::GetStyle().FontScaleMain;
    dialog_size(468,340);
    if (!gui::Begin("Select Avatar",&show_avatar_)) { gui::End(); return; }
    dialog_focus(show_avatar_);
    const bool focus=gui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    const float right=210*scale;
    const float left=std::max(92*scale,gui::GetContentRegionAvail().x-right-gui::GetStyle().ItemSpacing.x);
    const float height=std::max(112*scale,gui::GetContentRegionAvail().y-gui::GetFrameHeightWithSpacing()-6*scale);
    const bool opening=refresh || gui::IsWindowAppearing();
    bool confirm=false;
    if (gui::BeginChild("##library",{left,height})) {
        gui::TextUnformatted("Avatar Image");
        if (opening) gui::SetKeyboardFocusHere();
        gui::SetNextItemWidth(-1);
        int step=0;
        confirm=gui::InputTextWithHint("##search","Find an avatar",d.filter,sizeof(d.filter),
            ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_CallbackHistory,
            [](ImGuiInputTextCallbackData* ev) {
                *static_cast<int*>(ev->UserData)=ev->EventKey==ImGuiKey_UpArrow ? -1 : 1;
                return 0;
            },&step);
        const bool edited=gui::IsItemEdited();
        const auto filter=vchat::letters::lower(d.filter);
        std::vector<const AvatarChooser::Entry*> matches;
        int selected=0;
        const auto desired=vchat::ascii_lower(opening ? cfg.avatar : d.selected);
        for (const auto& entry:d.entries) {
            if (entry.words.find(filter)==std::string::npos) continue;
            if (entry.key==desired) selected=int(matches.size());
            matches.push_back(&entry);
        }
        if (!matches.empty()) selected=std::clamp(selected+step,0,int(matches.size())-1);
        if (confirm && matches.empty()) gui::SetKeyboardFocusHere(-1);
        if (gui::BeginChild("##tree",{0,0},ImGuiChildFlags_Borders)) {
            constexpr const char* groups[]={"This World","Common","Custom Avatars"};
            if (matches.empty()) gui::TextWrapped(d.entries.empty()?"No public avatars found.":"No matching avatars.");
            for (int i=0;i<int(matches.size());) {
                const int group=matches[i]->group;
                if (opening || edited || (step && matches[selected]->group==group))
                    gui::SetNextItemOpen(true);
                const bool expanded=gui::TreeNodeEx(groups[group],ImGuiTreeNodeFlags_DefaultOpen);
                for (;i<int(matches.size()) && matches[i]->group==group;++i) {
                    if (!expanded) continue;
                    const auto& name=matches[i]->name;
                    gui::PushID(i);
                    if (row(name,i==selected,ImGuiSelectableFlags_SelectOnNav)) {
                        selected=i;
                        if (gui::IsKeyPressed(ImGuiKey_Enter,false) || gui::IsKeyPressed(ImGuiKey_KeypadEnter,false))
                            confirm=true;
                    }
                    if (gui::IsItemHovered()) gui::SetTooltip("%s",shown(name).c_str());
                    if (i==selected && (opening || edited || step)) gui::SetScrollHereY();
                    gui::PopID();
                }
                if (expanded) gui::TreePop();
            }
        }
        gui::EndChild();
        const std::string name=matches.empty()?std::string{}:matches[selected]->name;
        if (d.selected!=name) {
            d.selected=name;
            d.changed=false;
            d.gesture.clear();
            d.preview=name.empty()?std::nullopt:scene.preview_avatar(name);
        }
    }
    gui::EndChild();
    gui::SameLine();
    if (gui::BeginChild("##preview",{0,height})) {
        gui::TextUnformatted("Preview");
        if (d.preview) {
            const auto& t=d.preview->texture;
            int pose=0;
            const auto at=gui::GetCursorScreenPos();
            const int button=int(std::round(23*scale));
            for (int i=0;i<7;++i) {
                const auto shortcut=static_cast<ImGuiKey>(ImGuiKey_1+i);
                const auto tip=std::string("Preview ")+gestures[i]+" ("+gesture_keys[i]+")";
                if (tool(Wave+i,tip.c_str(),{int(at.x),int(at.y)+i*button,button,button},
                         true,d.gesture==gestures[i],cfg.accessibility.high_contrast) ||
                    (focus && gui::IsKeyChordPressed(ctrl_key() | shortcut))) {
                    d.gesture=gestures[i];
                    d.start=gui::GetTime();
                }
            }
            if (const auto* gesture=vchat::avatar::find_gesture(d.gesture)) {
                const auto ms=static_cast<uint32_t>((gui::GetTime()-d.start)*1000);
                if (ms<gesture->length_ms()) pose=gesture->frame_at(ms);
                else d.gesture.clear();
            }
            gui::SetCursorScreenPos({at.x+button+6*scale,at.y});
            draw_avatar_preview(float(7*button),[&](int x,int y,int n) -> ImU32 {
                const size_t side=t.width;
                const auto offset=((pose*side+y*side/n)*side+x*side/n)*4;
                const auto* p=t.rgba.data()+offset;
                return IM_COL32(p[0],p[1],p[2],p[3]);
            });
            gui::TextWrapped("%s",shown(d.selected).c_str());
            gui::TextWrapped("%s",d.changed?"Image changed. Review it before choosing OK.":
                d.gesture.empty()?"Only you see these gestures.":d.gesture.c_str());
        } else if (!d.selected.empty()) {
            gui::TextWrapped("Could not load %s. Choose another public avatar.",shown(d.selected).c_str());
        } else {
            gui::TextWrapped("Choose an avatar on the left. OK applies your selection.");
        }
    }
    gui::EndChild();
    gui::Separator();
    gui::BeginDisabled(!d.preview);
    if ((gui::Button("OK",{64*scale,0}) || confirm) && d.preview && show_avatar_) {
        // A file could have been replaced or removed while the chooser was open.
        auto current=scene.preview_avatar(d.selected);
        if (!current || current->texture.rgba!=d.preview->texture.rgba) {
            d.preview=std::move(current);
            d.changed=true;
        } else {
            SDL_strlcpy(avatar_buf_,d.selected.c_str(),sizeof(avatar_buf_));
            if (cb.on_avatar_files_changed) cb.on_avatar_files_changed(d.selected);
            if (cb.on_set_avatar) cb.on_set_avatar(d.selected);
            show_avatar_=false;
        }
    }
    gui::EndDisabled();
    gui::SameLine();
    if (gui::Button("Cancel",{64*scale,0})) show_avatar_=false;
#ifndef __EMSCRIPTEN__
    gui::SameLine();
    if (gui::Button("Install from File...")) offer_custom_avatar(nullptr);
#endif
    if (d.entries.empty()) {
        gui::SameLine();
        if (gui::Button("Locate V-Chat files...")) {
            show_avatar_=false;
            show_asset_setup_=true;
            if (cb.on_rescan_vchat) cb.on_rescan_vchat();
        }
    }
    gui::End();
}

void ClientUi::custom_avatar_dialog(ClientConfig& cfg, const WorldScene& scene, const UiCallbacks& cb) {
    if (!custom_avatar_) return;
    auto& dialog=*custom_avatar_;
    const auto dir=custom::library(cfg.config_path);
    const bool remove=dialog.removing;
    const float scale=gui::GetStyle().FontScaleMain;
    dialog_size(448,338);
    if (gui::Begin(remove?"Remove Custom Avatar":"Install Custom Avatar",&dialog.visible)) {
        dialog_focus(dialog.visible);
        auto preview=[&](const std::filesystem::path& path) {
            dialog.preview.reset();
            dialog.pose=0;
            dialog.error.clear();
            try {
                auto sheet=custom::read(path);
                if (!remove && scene.has_builtin_avatar(sheet.name))
                    dialog.error="This name belongs to a world or avatar pack. Rename your export first.";
                else if (!remove && !custom::find(dir,sheet.name).empty())
                    dialog.error="Already installed. Select the existing copy, remove it first, or rename your export.";
                dialog.preview=std::move(sheet);
            } catch (const vchat::FormatError& ex) {
                dialog.error=ex.what();
            } catch (const std::exception&) {
                dialog.error="Could not read the file. Check the path and permissions.";
            }
        };
        bool focus_action=false;
        if (remove) {
            gui::TextUnformatted("Custom avatar to remove");
            const auto files=custom::names(dir);
            if (files.empty()) gui::TextWrapped("No custom avatars are installed in this profile.");
            else {
                gui::SetNextItemWidth(-1);
                if (gui::BeginCombo("##installed",dialog.selected.empty()?"Choose a copy":dialog.selected.c_str())) {
                    for (const auto& name:files)
                        if (gui::Selectable(name.c_str(),name==dialog.selected)) {
                            dialog.selected=name;
                            preview(dir/name);
                        }
                    gui::EndCombo();
                }
            }
        } else {
            gui::TextWrapped("Drop a Studio avatar here or paste the full path to a local PNG.");
            if (gui::IsWindowAppearing() && !dialog.preview_drop) gui::SetKeyboardFocusHere();
            const float button=gui::CalcTextSize("Preview").x+2*gui::GetStyle().FramePadding.x;
            gui::SetNextItemWidth(-button-gui::GetStyle().ItemSpacing.x);
            const bool submit=gui::InputText("##source",dialog.source,sizeof(dialog.source),
                ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
            if (gui::IsItemEdited()) { dialog.preview.reset(); dialog.error.clear(); }
            gui::SameLine();
            if (gui::Button("Preview") || submit || dialog.preview_drop) {
                dialog.preview_drop=false;
                std::string path=dialog.source;
                if (path.size()>=2 && path.front()=='"' && path.back()=='"')
                    path=path.substr(1,path.size()-2);
                dialog.preview.reset();
                try {
                    const auto file=std::filesystem::u8path(path);
                    if (!file.is_absolute() || path.rfind("\\\\",0)==0 || path.rfind("//",0)==0)
                        dialog.error="Enter a full local file path. URLs and network shares are not supported.";
                    else preview(file);
                } catch (const std::exception&) { dialog.error="Check the file path and try again."; }
                focus_action=dialog.preview.has_value() && dialog.error.empty();
            }
        }
        gui::Separator();
        if (dialog.preview) {
            const auto& sheet=*dialog.preview;
            draw_avatar_preview(std::round(112*scale),[&](int x,int y,int n) -> ImU32 {
                const int row=(dialog.pose*128+y*128/n)*128;
                const auto rgb=sheet.image.palette[sheet.image.pixels[row+x*128/n]];
                return rgb==vchat::avatar::kTransparent ? 0 : IM_COL32(rgb.r,rgb.g,rgb.b,255);
            });
            gui::SameLine();
            gui::BeginGroup();
            gui::TextWrapped("%s",sheet.name.c_str());
            gui::Text("20 poses  /  %u bytes",unsigned(sheet.bytes.size()));
            gui::Text("%d of 20   %s",dialog.pose+1,vchat::avatar::kFrameNames[dialog.pose]);
            if (gui::Button("Previous")) dialog.pose=(dialog.pose+19)%20;
            gui::SameLine();
            if (gui::Button("Next")) dialog.pose=(dialog.pose+1)%20;
            gui::EndGroup();
        } else if (!remove) {
            gui::TextWrapped("Use a public, indexed PNG up to 512 KiB with 20 stacked 128 x 128 poses and a pure green background.");
        }
        if (remove) {
            gui::TextWrapped("Moves only the installed copy to Custom Avatars / Removed. Your original export stays in place.");
            if (!dialog.selected.empty() && vchat::ascii_lower(cfg.avatar)==vchat::ascii_lower(dialog.selected))
                gui::TextWrapped("You will switch to Default.png.");
        } else {
            gui::TextWrapped("Saves a copy in this profile. The room sees only the filename. Other people need the same PNG to see your artwork.");
        }
        if (dir.empty()) dialog.error="Choose a local profile before managing custom avatars.";
        if (!dialog.error.empty()) {
            gui::PushStyleColor(ImGuiCol_Text,cfg.accessibility.high_contrast ? IM_COL32(255,225,65,255) : red);
            gui::TextWrapped("%s",dialog.error.c_str());
            gui::PopStyleColor();
        }
        gui::Separator();
        const bool ready=!dir.empty() && (remove ? !dialog.selected.empty() : dialog.preview && dialog.error.empty());
        gui::BeginDisabled(!ready);
        if (focus_action) gui::SetKeyboardFocusHere();
        if (gui::Button(remove?"Remove Copy":"Install and Use") && ready) {
            const auto name=remove?dialog.selected:dialog.preview->name;
            try {
                if (remove) custom::remove_copy(dir,name);
                else custom::install(dir,*dialog.preview);
                if (cb.on_avatar_files_changed) cb.on_avatar_files_changed(name);
                if (!remove || vchat::ascii_lower(cfg.avatar)==vchat::ascii_lower(name)) {
                    const char* next=remove?"Default.png":name.c_str();
                    SDL_strlcpy(avatar_buf_,next,sizeof(avatar_buf_));
                    if (cb.on_set_avatar) cb.on_set_avatar(next);
                }
                dialog.visible=false;
            } catch (const vchat::FormatError& ex) { dialog.error=ex.what(); }
              catch (const std::exception&) { dialog.error="Could not update Custom Avatars. Check folder permissions."; }
        }
        gui::EndDisabled();
        gui::SameLine();
        if (gui::Button("Cancel")) dialog.visible=false;
    }
    gui::End();
    if (!dialog.visible) custom_avatar_.reset();
}

// RichEdit uses one left margin for the whole paragraph. Wrapping each
// colored fragment as an ImGui item indents later rows under the sender.
void ClientUi::classic_transcript(const ClassicLayout& layout, const std::vector<ClientEvent>& log,
                                  bool connected, bool in_world, bool shortcuts, bool hc) {
    const auto r = layout.transcript;
    const auto px = [&](int n) { return int(std::round(n * layout.scale)); };
    auto& state = transcript_;
    const ImU32 bg = hc ? IM_COL32_BLACK : paper, fg = hc ? paper : IM_COL32_BLACK;
    panel("##conversation",r,bg);
    const float sizes[]={12.f, on_wine_ ? 14.f : 15.f,18.f};
    gui::PushFont(chat_font(),sizes[transcript_font_]);
    ImFont* normal = gui::GetFont();
    const float size = gui::GetFontSize();
    const int line_height = int(std::ceil(size));
    const int page = std::max(1,(r.h - px(4))/line_height);
    const int button = px(17), margin = px(4);

    struct Run { int row, x; ImFont* font; ImU32 color; std::string_view text; };
    struct Paragraph { int row; uint64_t seq; };
    std::vector<Run> runs;
    std::vector<Paragraph> paragraphs;
    if (!classic_lines_) classic_lines_=std::make_shared<ClassicLines>();
    classic_lines_->update(log);
    std::deque<ClassicLines::Line> hints;
    if (log.empty()) {
        hints.push_back({0,{{Look::Info,in_world ? "Use the arrow keys or W, A, S, D to move. Right-drag to look around." :
                                                   "Choose Room > Room List to explore a local world."}}});
        if (!connected) hints.push_back({0,{{Look::Info,"Choose Room > Connect to talk with other V-Chat users."}}});
    }
    const auto& lines=log.empty()?hints:classic_lines_->lines;      // runs borrow stable views into these
    const auto font_of=[&](Look look) {
        return look==Look::Name ? fonts::face(fonts::Face::ChatBold) :
               look==Look::To || look==Look::Info ? fonts::face(fonts::Face::ChatItalic) : normal;
    };
    const auto colour_of=[&](Look look) {
        constexpr auto blue=IM_COL32(0,0,255,255);
        return hc || look==Look::Plain ? fg : look==Look::Error ? red : look==Look::Info ? IM_COL32(0,128,0,255) : blue;
    };
    int rows = 0;
    auto arrange = [&](int width) {
        rows=0;
        runs.clear();
        paragraphs.clear();
        for (const auto& line:lines) {
            paragraphs.push_back({rows,line.seq});
            int x=0;
            for (const auto& piece:line.pieces) {
                ImFont* font=font_of(piece.look);
                std::string_view text=piece.text;
                while (!text.empty()) {
                    if (x>=width) { ++rows; x=0; }
                    const char* start=text.data();
                    const auto newline=text.find('\n');
                    const char* end=start+std::min(text.size(),newline);
                    const char* cut=font->CalcWordWrapPosition(size,start,end,float(width-x));
                    const int advance=int(std::round(font->CalcTextSizeA(size,1e6f,0,start,cut).x));
                    if (x && x+advance>width) { ++rows; x=0; continue; }
                    if (start!=cut) runs.push_back({rows,x,font,colour_of(piece.look),text.substr(0,cut-start)});
                    x+=advance;
                    text.remove_prefix(cut-start);
                    if (cut==end && newline==std::string_view::npos) break;
                    if (cut==end) text.remove_prefix(1);
                    else while (!text.empty() && text.front()==' ') text.remove_prefix(1);
                    ++rows;
                    x=0;
                }
            }
            ++rows;
        }
    };
    // RichEdit reserves the scrollbar gutter even before the history fills.
    // Keep line breaks stable when the first extra row arrives.
    arrange(std::max(1,r.w-2*margin-button));
    const int last=std::max(0,rows-page);
    int first=state.first<0 ? last : std::min(last,state.first);
    // Preserve the reading position when new messages evict older history.
    if (state.anchor) {
        first=0;
        for (const auto& p:paragraphs)
            if (p.seq==state.anchor) { first=std::min(last,p.row+state.anchor_line); break; }
    }

    auto& io=gui::GetIO();
    const bool hover=gui::IsWindowHovered();
    if (gui::IsMouseClicked(0)) state.focused=hover;
    if (shortcuts && gui::IsKeyChordPressed(ImGuiKey_F6)) {
        state.focused=!state.focused;
        if (state.focused) gui::SetWindowFocus();
        else focus_chat_=true;
    }
    if (!gui::IsWindowFocused()) state.focused=false;
    if (state.focused && shortcuts) {
        if (gui::IsKeyPressed(ImGuiKey_Escape,false) || gui::IsKeyPressed(ImGuiKey_Enter,false)) {
            focus_chat_=gui::IsKeyPressed(ImGuiKey_Enter,false);
            state.focused=false;
        }
        if (gui::IsKeyPressed(ImGuiKey_Home)) first=0;
        if (gui::IsKeyPressed(ImGuiKey_End)) first=last;
        if (gui::IsKeyPressed(ImGuiKey_UpArrow)) --first;
        if (gui::IsKeyPressed(ImGuiKey_DownArrow)) ++first;
    }
    if (shortcuts && (state.focused || ctrl_down())) {
        if (gui::IsKeyPressed(ImGuiKey_PageUp)) first-=page;
        if (gui::IsKeyPressed(ImGuiKey_PageDown)) first+=page;
    }
    if (hover && last && !ctrl_down()) {
        state.wheel+=io.MouseWheel*3.f;
        first-=int(state.wheel);
        state.wheel-=int(state.wheel);
    }
    first=std::clamp(first,0,last);

    auto* dl=gui::GetWindowDrawList();
    if (r.h>=px(14)) {
        const int x=r.x+r.w-button-px(1);
        const int inset=px(1), arrow=std::min(button,(r.h-px(12))/2);
        const int top=r.y+inset+arrow, track=r.h-2*(arrow+inset);
        const int thumb=std::min(track-1,std::max(px(16),track*page/std::max(rows,1)));
        const int travel=track-thumb;
        const auto thumb_y=[&] { return top + int(std::round(float(first)*travel/std::max(last,1))); };
        gui::SetCursorScreenPos(pos(x,r.y));
        gui::BeginDisabled(!last);
        gui::InvisibleButton("##scroll",pos(button,r.h));
        const int y=int(io.MousePos.y);
        if (gui::IsItemActivated()) {
            state.grab=(y>=thumb_y() && y<thumb_y()+thumb)?y-thumb_y():-1;
        }
        if (gui::IsItemActive()) {
            if (state.grab>=0) {
                const int moved=std::clamp(y-top-state.grab,0,travel);
                first=int(std::round(float(moved)*last/travel));
            } else if (gui::IsMouseClicked(0,true)) {
                if (y<top) --first;
                else if (y>=top+track) ++first;
                else if (y<thumb_y()) first-=page;
                else if (y>=thumb_y()+thumb) first+=page;
                first=std::clamp(first,0,last);
            }
        }
        const ImU32 edge=hc?paper:IM_COL32(174,174,174,255);
        const bool active=gui::IsItemActive();
        if (!hc) dl->AddRectFilled(pos(x,r.y+inset),pos(x+button,r.y+r.h-inset),on_wine_?IM_COL32(245,245,245,255):face);
        auto box=[&](int y0,int h,bool down) {
            const ImVec2 a=pos(x,y0),b=pos(x+button,y0+h);
            dl->AddRectFilled(a,b,down?(hc?paper:IM_COL32(207,227,250,255)):bg,float(px(2)));
            dl->AddRect(a,b,edge,float(px(2)));
        };
        for (int sign:{-1,1}) {
            const int start=sign<0?r.y+inset:top+track;
            const bool pressed=active && state.grab<0 && y>=start && y<start+arrow;
            box(start,arrow,pressed);
            const int mid=x+button/2,cy=start+arrow/2;
            const ImU32 c=hc?(pressed?ink:paper):IM_COL32(83,83,83,255);
            dl->AddLine(pos(mid-px(4),cy-sign*px(2)),pos(mid,cy+sign*px(2)),c,layout.scale);
            dl->AddLine(pos(mid,cy+sign*px(2)),pos(mid+px(4),cy-sign*px(2)),c,layout.scale);
        }
        if (last) box(thumb_y(),thumb,active && state.grab>=0);
        gui::EndDisabled();
    }
    state.first=first==last?-1:first;
    state.anchor=0;
    if (state.first>=0) for (const auto& p:paragraphs) {
        if (p.row>first) break;
        state.anchor=p.seq;
        state.anchor_line=first-p.row;
    }
    // At the live edge the newest RichEdit row sits against the bottom.
    const int y0=(last && first==last) ? r.y+r.h-px(2)-page*line_height : r.y+px(2);
    for (const auto& run:runs) {
        if (run.row<first) continue;
        if (run.row>=first+page) break;
        dl->AddText(run.font,size,pos(r.x+margin+run.x,y0+(run.row-first)*line_height),
                    run.color,run.text.data(),run.text.data()+run.text.size());
    }
    if (state.focused)
        dl->AddRect(pos(r.x,r.y),pos(r.x+r.w,r.y+r.h),hc?paper:IM_COL32(45,101,160,255));
    gui::PopFont();
    gui::End();
}

void ClientUi::classic_frame(ClientConfig& cfg, const WorldScene& scene, const IrcSession& irc,
                             const std::string& hovered, const std::vector<ClientEvent>& log,
                             bool overview, const UiCallbacks& cb) {
    const auto size = gui::GetIO().DisplaySize;
    const int width = int(size.x), height = int(size.y);
    if (width <= 0 || height <= 0) return;
    const auto measure = [&]() {
        return ClassicLayout::measure(width, height, applied_scale_, cfg.classic_transcript_height, on_wine_);
    };
    auto layout = measure();
    const auto px = [&](float n){ return int(std::round(n*layout.scale)); };
    const bool hc = cfg.accessibility.high_contrast;
    if (hc) clear_classic_art();
    else select_classic_art(cfg.vchat_root, cfg.vchat_binaries_dir);
    const ImU32 bg = hc ? IM_COL32_BLACK : paper, fg = hc ? paper : IM_COL32_BLACK;
    const ImU32 chrome = hc ? IM_COL32_BLACK : on_wine_ ? IM_COL32(245,245,245,255) : face;
    const bool connected = irc.is_connected(), joined = irc.is_joined(), joining = connected && irc.is_joining();
    const bool connecting = irc.phase() == IrcSession::Phase::Connecting;
    const auto scope = connected ? irc.server()+":"+std::to_string(irc.port()) : "local\n"+cfg.vchat_root;
    visits_.observe(scope, connected ? (joined ? irc.channel() : "") :
                    (scene.folder() ? scene.folder()->folder() : ""), joining);
    // Never redirect a draft to somebody else after reconnecting or changing rooms.
    const auto room = joined ? scope+"\n"+irc.channel() : std::string{};
    if (private_room_ != room) {
        private_room_=room;
        if (joined) {
            cfg.channel=irc.channel();
            SDL_strlcpy(channel_buf_,cfg.channel.c_str(),sizeof(channel_buf_));     // for the next connection
        }
        private_chat_=false;
        show_enter_room_=show_room_list_=show_find_member_=show_profile_=false;
        whisper_input_.clear();
        whisper_target_.clear();
    }
    const std::string me = connected ? irc.nick() : cfg.nick;
    EmojiField& input = private_chat_ ? whisper_input_ : chat_input_;
    auto people = irc.members();
    auto recipient = [&] {
        return std::find_if(people.begin(),people.end(),[&](const auto& m){return m.nick==whisper_target_;});
    };
    const auto selection=recipient();
    const bool selected_member=joined && private_chat_ && selection!=people.end();
    const bool ignoring=selected_member && selection->ignored;
    auto toggle_ignore=[&] {
        // Never switch a private draft into the public composer.
        if (selected_member && cb.on_set_ignored) cb.on_set_ignored(selection->nick,!ignoring);
    };
    auto profile=[&] { profile_nick_=whisper_target_; show_profile_=true; };

    auto transcript = [&]() {
        std::string all;
        for (const auto& e:log) all += message(e) + "\r\n";
        return all;
    };
    if (history_file_) {
        std::string problem;
        {
            std::lock_guard<std::mutex> guard(history_file_->lock);
            problem.swap(history_file_->problem);
        }
        if (!problem.empty() && cb.on_problem) cb.on_problem("Could not save the conversation: "+problem);
    }
    auto save = [&](bool save_as=false) {
#ifndef __EMSCRIPTEN__
        if (!history_file_) history_file_=std::make_shared<ClassicHistoryFile>();
        std::string dest;
        {
            std::lock_guard<std::mutex> guard(history_file_->lock);
            if (history_file_->pending) return;
            history_file_->pending=true;
            dest=history_file_->path;
        }
        auto* data=new HistorySave{history_file_,transcript()};
        if (!save_as && !dest.empty()) {
            const char* files[]={dest.c_str(),nullptr};
            save_log(data,files,0);
        } else {
            SDL_ShowSaveFileDialog(save_log,data,nullptr,nullptr,0,dest.empty()?"Conversation.txt":dest.c_str());
        }
#else
        (void)save_as;
        gui::SetClipboardText(transcript().c_str());
#endif
    };
    auto copy = [&]() { gui::SetClipboardText(transcript().c_str()); };
    auto paste = [&]() {
        char* data = SDL_GetClipboardText();
        if (data) {
            input.insert(text::one_line(data));
            SDL_free(data);
            focus_chat_ = true;
        }
    };
    auto setup = [&]() { show_asset_setup_=true; if (cb.on_rescan_vchat) cb.on_rescan_vchat(); };
    auto whisper = [&](const std::string& nick) {
        if (nick!=whisper_target_) whisper_input_.clear();
        whisper_target_=nick;
        private_chat_=true;
        focus_chat_=true;
    };
    auto find_member = [&](bool move=false) {
        member_filter_[0]=0;
        member_choice_.clear();
        move_to_member_=move;
        show_find_member_=true;
    };
    auto enter = [&]() {
        if (connected) {
            room_name_[0]=room_key_[0]=0;
            room_refocus_=true;
            show_enter_room_=true;
        } else show_connect_=true;
    };
    auto list_rooms = [&]() {
        if (connected) show_room_list_=true;
        else show_worlds_=true;
    };
    auto visit = [&](int index) {
        const auto& dest=visits_.destinations[index];
        visits_.pending=index;
        if (connected) {
            if (cb.on_join_channel) cb.on_join_channel(dest);
        } else if (cb.on_open_world) cb.on_open_world(dest);
    };
    const bool back=visits_.current>0;
    const bool forward=visits_.current+1<int(visits_.destinations.size());
    bool say_command=false, think_command=false, emote_command=false, whisper_command=false;
    // Ctrl commands remain usable while composing. Leave text-editing keys to
    // the active input and never send a command from a dialog or a key rebind.
    const bool shortcuts=!classic_dialog_active_ && rebinding_slot_<0 && !gui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup)
        && (!gui::GetIO().WantTextInput || chat_input_.active() || whisper_input_.active())
        && !show_connect_ && !show_settings_ && !show_asset_setup_ && !show_enter_room_ && !show_find_member_;
    classic_dialog_active_=false;
    auto ctrl=[&](ImGuiKey key) { return shortcuts && gui::IsKeyChordPressed(ctrl_key() | key); };
    if (ctrl(ImGuiKey_G) && scene.loaded() && cb.on_go_to_entry) cb.on_go_to_entry();
    if (ctrl(ImGuiKey_O) && cb.on_toggle_camera) cb.on_toggle_camera();
    if (ctrl(ImGuiKey_R)) enter();
    if (ctrl(ImGuiKey_S) && !log.empty()) save();
    if (ctrl(ImGuiKey_F) && joined && scene.loaded()) find_member(true);
    if (ctrl(ImGuiKey_W) && joined) whisper_command=true;
    bool emoji_command=ctrl(ImGuiKey_Period);
    if (!private_chat_ && joined) {
        think_command=ctrl(ImGuiKey_T);
        emote_command=ctrl(ImGuiKey_E);
    }
    bool ask_help=false;
    if (shortcuts && gui::IsKeyPressed(ImGuiKey_F1,false)) {
        if (gui::GetIO().KeyShift) ask_help=true;
        else show_help_=true;
    }
    for (int i=0;i<7;++i)
        if (ctrl(ImGuiKey(ImGuiKey_1+i)) && cb.on_gesture) cb.on_gesture(gestures[i]);

    // Use the original gap as a grab handle. Track the grab point in screen
    // coordinates so a fast drag or a change in scale doesn't accumulate error.
    const auto divider = layout.divider();
    gui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1,1));
    panel("##divider", divider, IM_COL32(0,0,0,0));
    gui::InvisibleButton("##resize-chat",pos(divider.w,divider.h));
    if (gui::IsItemHovered() || gui::IsItemActive()) gui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    if (gui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        gui::SetTooltip("Drag to resize chat. Double-click to restore.");
    if (gui::IsItemActivated()) divider_grab_=gui::GetMousePos().y-divider.y;
    const bool reset = gui::IsItemHovered() && gui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (reset) cfg.classic_transcript_height=0;
    else if (gui::IsItemActive() && gui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const float pixels = gui::GetMousePos().y - divider_grab_ - layout.transcript.y;
        cfg.classic_transcript_height = std::clamp(int(std::round(pixels/layout.scale)),40,600);
        // Don't remember a value outside the current window as a hidden overshoot.
        cfg.classic_transcript_height = int(std::round(measure().transcript.h/layout.scale));
    }
    if ((reset || (gui::IsItemDeactivated() && gui::GetMouseDragDelta().y != 0)) &&
        !cfg.config_path.empty() && cb.on_options_changed) cb.on_options_changed();
    gui::End();
    gui::PopStyleVar();
    layout = measure();
    classic_viewport_ = layout.world;

    // Reclaim chrome space for the transcript and input without moving the
    // renderer's 3D viewport or changing the screen coordinates used for picking.
    if (!main_toolbar_ && !gesture_toolbar_) {
        layout.transcript.y-=layout.toolbar.h;
        layout.transcript.h+=layout.toolbar.h;
        layout.members.y-=layout.toolbar.h;
        layout.members.h+=layout.toolbar.h;
    }
    if (!status_bar_) {
        layout.members.h+=layout.status.h;
        layout.compose.y+=layout.status.h/2;
    }
    const auto& world = layout.world;
    auto* base = gui::GetBackgroundDrawList();
    base->AddRectFilled({0,0},pos(width,world.y),chrome);
    base->AddRectFilled(pos(0,world.y+world.h),size,chrome);
    base->AddRectFilled(pos(0,world.y),pos(world.x,height),chrome);
    base->AddRectFilled(pos(world.x+world.w,world.y),size,chrome);
    for (Pane p : {layout.transcript,world,layout.members}) bevel(base,{p.x-2,p.y-2,p.w+4,p.h+4},true);

    gui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.f, std::max(1.f,(layout.toolbar.y-gui::GetFontSize())*.5f)));
    gui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2((on_wine_?6.f:7.f)*layout.scale,4.f));
    gui::PushStyleColor(ImGuiCol_PopupBg,bg);
    gui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,hc ? gui::GetStyle().WindowBorderSize : 0.f);
    if (gui::BeginMainMenuBar()) {
        gui::SetCursorPosX(float(px(3)));
        const auto heading=[&](ImGuiKey key,const char* label){return submenu(key,label,true,shortcuts);};
        if (heading(ImGuiKey_F,"File")) {
#ifndef __EMSCRIPTEN__
            if (item(ImGuiKey_S,"Save History",!log.empty(),"Ctrl+S")) save();
            if (item(ImGuiKey_A,"Save History As...",!log.empty())) save(true);
#else
            if (item(ImGuiKey_C,"Copy History",!log.empty(),"Ctrl+S")) save();
#endif
            if (gui::MenuItem("V-Chat files...")) setup();
#ifndef __EMSCRIPTEN__
            gui::Separator();
            if (item(ImGuiKey_X,"Exit") && cb.on_exit) cb.on_exit();
#endif
            gui::EndMenu();
        }
        if (heading(ImGuiKey_E,"Edit")) {
            if (item(ImGuiKey_T,"Cut Message",!input.empty(),on_a_mac() ? "Cmd+X" : "Ctrl+X")) {
                gui::SetClipboardText(input.text().c_str());
                input.clear();
                focus_chat_=true;
            }
            if (item(ImGuiKey_C,"Copy Message",!input.empty(),on_a_mac() ? "Cmd+C" : "Ctrl+C")) gui::SetClipboardText(input.text().c_str());
            if (item(ImGuiKey_P,"Paste",SDL_HasClipboardText(),on_a_mac() ? "Cmd+V" : "Ctrl+V")) paste();
            if (item(ImGuiKey_L,"Select All",!input.empty(),on_a_mac() ? "Cmd+A" : "Ctrl+A")) input.select_all();
            if (item(ImGuiKey_E,"Emoji...",true,"Ctrl+.")) emoji_command=true;
            gui::Separator();
            if (gui::MenuItem("Copy History",nullptr,false,!log.empty())) copy();
            if (item(ImGuiKey_H,"Clear History",!log.empty()) && cb.on_clear_history)
                cb.on_clear_history();
            gui::EndMenu();
        }
        if (heading(ImGuiKey_V,"View")) {
            if (item(ImGuiKey_G,"Go to Entry Point",scene.loaded(),"Ctrl+G") && cb.on_go_to_entry)
                cb.on_go_to_entry();
            gui::Separator();
            if (item(ImGuiKey_V,"Overview",true,"Ctrl+O",overview) && cb.on_toggle_camera) cb.on_toggle_camera();
            gui::Separator();
            if (item(ImGuiKey_T,"Main Toolbar",true,nullptr,main_toolbar_)) main_toolbar_=!main_toolbar_;
            if (item(ImGuiKey_E,"Gesture Toolbar",true,nullptr,gesture_toolbar_)) gesture_toolbar_=!gesture_toolbar_;
            if (item(ImGuiKey_B,"Status Bar",true,nullptr,status_bar_)) status_bar_=!status_bar_;
            gui::Separator();
            if (submenu(ImGuiKey_F,"Font")) {
                constexpr const char* sizes[]={"Small font","Medium font","Large font"};
                constexpr ImGuiKey letters[]={ImGuiKey_S,ImGuiKey_M,ImGuiKey_L};
                for (int i=0;i<3;++i)
                    if (item(letters[i],sizes[i],true,nullptr,i==transcript_font_)) transcript_font_=i;
                gui::EndMenu();
            }
            gui::Separator();
            if (item(ImGuiKey_M,"Message of the Day...",connected)) show_motd_=true;
            gui::Separator();
            gui::MenuItem("Accessible transcript",nullptr,&show_a11y_log_);
            if (gui::MenuItem("Modern renderer","F2") && cb.on_switch_renderer) cb.on_switch_renderer(RendererMode::Modern);
            gui::Separator();
            if (item(ImGuiKey_O,"Options...")) show_settings_=true;
            gui::EndMenu();
        }
        if (heading(ImGuiKey_R,"Room")) {
            if (item(ImGuiKey_E,"Enter / Create Room...",true,"Ctrl+R")) enter();
            if (item(ImGuiKey_B,"Back",back)) visit(visits_.current-1);
            if (item(ImGuiKey_F,"Forward",forward)) visit(visits_.current+1);
            gui::Separator();
            if (item(ImGuiKey_P,"Room Properties...",scene.loaded() || connected)) show_properties_=true;
            if (item(ImGuiKey_L,connected ? "Room List (visited)..." : "Room List (local)...")) list_rooms();
            if (connected && gui::MenuItem("Open Local World...")) show_worlds_=true;
            gui::Separator();
            if (connecting) {
                if (item(ImGuiKey_C,"Cancel Connect") && cb.on_disconnect) cb.on_disconnect();
            } else if (item(ImGuiKey_C,"Connect...")) show_connect_=true;
            if (item(ImGuiKey_D,"Disconnect",connected) && cb.on_disconnect) cb.on_disconnect();
            gui::Separator();
            if (scene.hotlinks().empty()) gui::TextDisabled("No portals or links");
            for (int i=0; i<int(scene.hotlinks().size()); ++i) {
                const auto& l=scene.hotlinks()[i];
                gui::PushID(i);
                if (gui::MenuItem(shown(l.description.empty()?l.object:l.description).c_str(),nullptr,false,l.enabled)
                    && cb.on_activate_hotlink) cb.on_activate_hotlink(i);
                gui::PopID();
            }
            gui::EndMenu();
        }
        if (heading(ImGuiKey_A,"Avatar")) {
            if (item(ImGuiKey_A,"Select Avatar...")) show_avatar_=true;
            gui::Separator();
            if (item(ImGuiKey_S,"Say",true,"Enter")) say_command=true;
            if (item(ImGuiKey_T,"Think",!private_chat_ && joined && !chat_input_.empty(),"Ctrl+T")) think_command=true;
            if (item(ImGuiKey_E,"Emote",!private_chat_ && joined && !chat_input_.empty(),"Ctrl+E")) emote_command=true;
            if (item(ImGuiKey_W,"Whisper",joined,"Ctrl+W")) whisper_command=true;
            gui::Separator();
            if (submenu(ImGuiKey_G,"Gestures")) {
                constexpr ImGuiKey letters[]={ImGuiKey_W,ImGuiKey_S,ImGuiKey_F,ImGuiKey_H,ImGuiKey_D,ImGuiKey_A,ImGuiKey_L};
                for (int i=0;i<7;++i)
                    if (item(letters[i],gestures[i],true,gesture_keys[i]) && cb.on_gesture) cb.on_gesture(gestures[i]);
                gui::EndMenu();
            }
#ifndef __EMSCRIPTEN__
            if (submenu(ImGuiKey_U,"Custom Avatar")) {
                if (item(ImGuiKey_I,"Install from File...")) offer_custom_avatar(nullptr);
                if (item(ImGuiKey_R,"Remove...")) {
                    offer_custom_avatar(nullptr);
                    custom_avatar_->removing=true;
                }
                gui::EndMenu();
            }
#endif
            gui::Separator();
            if (item(ImGuiKey_P,"Change Profile...")) ask_nickname(cfg,irc);
            gui::EndMenu();
        }
        if (heading(ImGuiKey_M,"Member")) {
            if (item(ImGuiKey_P,"Profile",selected_member)) profile();
            if (item(ImGuiKey_F,"Find Member...",joined && scene.loaded(),"Ctrl+F")) find_member(true);
            if (item(ImGuiKey_I,"Ignore Members",selected_member,nullptr,ignoring)) toggle_ignore();
            if (item(ImGuiKey_S,"Show Spectators",true,nullptr,show_spectators_)) show_spectators_=!show_spectators_;
            if (gui::MenuItem("Talk to the room")) { private_chat_=false; focus_chat_=true; }
            if (people.empty()) gui::TextDisabled("No other members");
            for (const auto& m:people) {
                gui::PushID(m.nick.c_str());
                if (gui::MenuItem(shown("Whisper to "+m.nick).c_str())) whisper(m.nick);
                gui::PopID();
            }
            gui::EndMenu();
        }
        if (heading(ImGuiKey_H,"Help")) {
            if (item(ImGuiKey_H,"Help Topics...",true,"F1")) show_help_=true;
            if (item(ImGuiKey_W,context_title,true,"Shift+F1")) ask_help=true;
            gui::Separator();
            if (item(ImGuiKey_A,"About OpenVChat...")) show_about_=true;
            gui::EndMenu();
        }
        gui::EndMainMenuBar();
    }
    gui::PopStyleColor();
    gui::PopStyleVar(3);

    const auto bar=layout.toolbar;
    int side=px(24);
    const bool inspecting=gui::IsPopupOpen(context_title);
    std::vector<HelpTarget> targets;
    auto explain=[&](Pane bounds,const char* label,const char* description,bool enabled=true) {
        if (inspecting) targets.push_back({bounds,label,description,enabled});
    };
    std::string tool_status;
    if (main_toolbar_ || gesture_toolbar_) {
        panel("##tools",bar,chrome);
        auto* dl=gui::GetWindowDrawList();
        const auto shade=on_wine_ ? IM_COL32(166,166,166,255) : IM_COL32(160,160,160,255);
        dl->AddRectFilled(pos(0,bar.y),pos(width,bar.y+1),shade);
        dl->AddRectFilled(pos(0,bar.y+1),pos(width,bar.y+2),paper);
        int x=px(6);
        auto next = [&](int id, const char* label, bool enabled=true, bool checked=false) {
            const Pane bounds{x,bar.y+px(on_wine_ ? 5.f : 4.f),side,px(23)};
            bool pressed=tool(id,label,bounds,enabled,checked,hc,on_wine_);
            if (inspecting) {
                const char* details[]={
#ifndef __EMSCRIPTEN__
                    "Save up to 300 recent lines, including whispers. The first save asks for a file. Use File > Save History As for a new destination.",
#else
                    "Copy the conversation history, including whispers, to the clipboard.",
#endif
                    "Show or hide people who haven't announced V-Chat support. They still see room messages and count toward the total.",
                    "Select another person in the list, then open their shared details. This does not edit your own profile.",
                    "Select a member first. Ignore hides their messages and gestures for you. Select their name again to stop ignoring them.",
                    "Open the connection dialog to choose a server, nickname and room. Disconnect first to switch servers.",
                    "Leave the current server and stop receiving messages. This button becomes available after connecting.",
                    "Stop trying to connect. To leave after connecting, choose Disconnect.",
                    "Enter a room by name. The server decides whether a new room may be created. When offline, this opens Connect.",
                    connected ? "Choose a room you visited on this server during this session." : "Browse the local worlds installed on this computer.",
                    "Revisit the previous room or local world. Visit a second destination to build a history.",
                    "Return to a later destination after using Go Back. A new destination replaces the forward history.",
                    "Choose a control to read about it without activating it. Escape closes this window. F1 opens Help Topics."
                };
                explain(bounds,id==CancelConnect?"Cancel Connect":label,id<=Help?details[id] : joined ?
                    "Play this gesture on your portrait and send it to the room. Use Select Avatar to preview gestures privately." :
                    "Preview this gesture on your portrait. Once you join a room, other members can see your gestures too.",enabled);
            }
            if (gui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                constexpr const char* hints[]={
                    "Saves the conversation history.","Shows or hides spectators.",
                    "Shows the selected member's shared details.","Ignores the selected member.",
                    "Connects to a chat server.","Disconnects from this server.",
                    "Stops a pending connection.","Enters or creates a room.",
                    "Shows the list of rooms.","Goes to the previous room.","Goes to the next room.",
                    "Explains the control you choose."
                };
                tool_status=id<=Help?hints[id]:label;
                if (id==Ignore && ignoring) tool_status="Shows new messages from this member again.";
            }
            x+=side;
            return pressed;
        };
        auto split = [&](){
            if (on_wine_ && !hc) {
                const int line=x+px(2);
                dl->AddRectFilled(pos(line,bar.y+px(7)),pos(line+1,bar.y+px(26)),IM_COL32(174,174,174,255));
            }
            x+=px(8);
        };
        if (main_toolbar_) {
            if(next(Save,"Save History (Ctrl+S)",!log.empty())) save();
            split();
            if(next(Spectators,"Show Spectators",true,show_spectators_)) show_spectators_=!show_spectators_;
            if(next(Profile,"Member Profile",selected_member)) profile();
            if(next(Ignore,ignoring?"Stop Ignoring":"Ignore",selected_member,ignoring)) toggle_ignore();
            split();
            if(next(Connect,"Connect",!connected && !connecting)) show_connect_=true;
            if(next(Disconnect,"Disconnect",irc.is_connected()) && cb.on_disconnect) cb.on_disconnect();
            if(next(CancelConnect,"Cancel Connect",connecting) && cb.on_disconnect) cb.on_disconnect();
            split();
            if(next(Door,"Enter / Create Room (Ctrl+R)")) enter();
            if(next(Rooms,"Room List")) list_rooms();
            if(next(Back,"Go Back",back)) visit(visits_.current-1);
            if(next(Forward,"Go Forward",forward)) visit(visits_.current+1);
            split();
            if(next(Help,"Context-sensitive Help (Shift+F1)",true,inspecting)) ask_help=true;
            if (gesture_toolbar_) {
                auto toolbar_edge=[&](int x) {
                    dl->AddRectFilled(pos(x,bar.y+px(2)),pos(x+1,bar.y+bar.h),shade);
                    dl->AddRectFilled(pos(x+1,bar.y+px(2)),pos(x+2,bar.y+bar.h),paper);
                };
                toolbar_edge(x+px(6));
                x+=px(14);
                toolbar_edge(x+7*side+px(6));
            }
        }
        if (gesture_toolbar_) for(int i=0;i<7;++i) {
            const auto tip=std::string(gestures[i])+" ("+gesture_keys[i]+")";
            if(next(Wave+i,tip.c_str()) && cb.on_gesture) cb.on_gesture(gestures[i]);
        }
        gui::End();
    }

    gui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{0,0});
    classic_transcript(layout,log,connected,scene.loaded(),shortcuts,hc);

    const auto list=layout.members;
    const bool target=joined && recipient()!=people.end();
    const int photo=std::min({px(128), list.w, list.h/3});
    panel("##members",{list.x,list.y,list.w,list.h-photo},bg);
    gui::SetCursorPos(pos(px(2),px(2)));
    auto member = [&](const std::string& nick, bool self, bool ignored=false) {
        auto at=gui::GetCursorScreenPos();
        gui::PushID(nick.c_str());
        if(gui::Selectable("##member",!self && private_chat_ && target && nick==whisper_target_,0,
                           ImVec2(0,float(px(17))))) {
            if (self) private_chat_=false;
            else {
                whisper(nick);
            }
        }
        auto* d=gui::GetWindowDrawList();
        d->AddCircle({at.x+px(10),at.y+px(8)},float(px(7)),fg,16);
        if (!ignored)
            for(float row:{5.f,7.f,9.f,11.f}) d->AddLine({at.x+px(7),at.y+px(row)},{at.x+px(14),at.y+px(row)},fg);
        d->AddLine({at.x+px(7),at.y+px(13)},{at.x+px(5),at.y+px(16)},fg);
        d->AddText(chat_font(),gui::GetFontSize(),{at.x+px(20),at.y+px(1)},fg,
                   shown(ignored?nick+" (ignored)":nick).c_str());
        if (ignored && gui::IsItemHovered()) gui::SetTooltip("%s is ignored here. Select them and use Member > Ignore Members to undo.",shown(nick).c_str());
        gui::PopID();
    };
    // IrcSession supplies the remote list in case-insensitive nickname order.
    const auto mine=vchat::ascii_lower(me);
    auto self=std::lower_bound(people.begin(),people.end(),mine,[](const auto& m,const auto& name) {
        return vchat::ascii_lower(m.nick)<name;
    });
    auto remote=[&](const auto& m) {
        if (!m.ignored && (show_spectators_ || m.uses_vchat)) member(m.nick,false);
    };
    for (auto i=people.begin();i!=self;++i) remote(*i);
    member(me,true);
    for (auto i=self;i!=people.end();++i) remote(*i);
    // Stock places ignored members last, with an empty speech bubble.
    // Always keep them reachable, even with spectators hidden.
    for (const auto& m:people) if (m.ignored) member(m.nick,false,true);
    gui::End();
    gui::PopStyleVar();

    panel("##self",{list.x,list.y+list.h-photo,list.w,photo},bg);
    if(void* texture=cb.portrait ? cb.portrait() : nullptr) {
        int frame=0;
        if (const auto* g=vchat::avatar::find_gesture(preview_name_)) {
            auto ms=static_cast<uint32_t>((gui::GetTime()-preview_start_)*1000);
            if (ms<g->length_ms()) frame=g->frame_at(ms);
            else preview_name_.clear();
        }
        gui::SetCursorPosX(float((list.w-photo)/2));
        gui::Image(reinterpret_cast<ImTextureID>(texture),pos(photo,photo),
                   ImVec2(0,frame/20.f),ImVec2(1,(frame+1)/20.f));
        if(gui::IsItemClicked()) show_avatar_=true;
        gui::SetItemTooltip("Choose your avatar");
    }
    gui::End();

    const auto compose=layout.compose;
    panel("##compose",compose,chrome);
    const int icons=compose.x+compose.w-4*side-px(5);
    const int lead=private_chat_?std::min(px(155),compose.w/3):0;
    if (private_chat_) {
        gui::SetCursorPosY(float(px(8)));
        gui::PushTextWrapPos(float(lead));
        gui::TextUnformatted(shown("To "+whisper_target_).c_str());
        gui::PopTextWrapPos();
    }
    gui::SetCursorPos(pos(lead,0));
    auto send_public = [&](bool emote, bool think) {
        if (!chat_input_.empty() && cb.on_send_chat)
            cb.on_send_chat((think ? "/me thinks " : emote ? "/me " : "")+chat_input_.take());
        focus_chat_=true;
    };
    // Dispatch keyboard and menu actions before laying out the input. Moving
    // focus to its empty replacement in the same frame keeps typing continuous.
    if (!private_chat_ && (think_command || emote_command)) send_public(emote_command,think_command);
    if (focus_chat_) { input.focus(); focus_chat_=false; }
    gui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(4.f*layout.scale,(on_wine_ ? 7.5f : 7.f)*layout.scale));
    const float smiley=gui::GetFontSize()*1.12f+2*gui::GetStyle().FramePadding.x;       // the emoji button's width
    const bool submit=input.draw(private_chat_?"##private":"##room","",compose.x+compose.w-icons+px(6)+smiley);
    gui::SameLine(0,float(px(2)));
    EmojiPicker& picker=private_chat_?whisper_emoji_:chat_emoji_;
    if (emoji_command) picker.open();
    if (picker.draw("emoji",input,cfg) && cb.on_save_settings) cb.on_save_settings();
    gui::PopStyleVar();
    auto button=[&](Icon icon,const char* tip,bool enabled) {
        const Pane bounds{icons+(icon-Say)*side,compose.y+px(3),side,px(23)};
        const bool hit=tool(icon,tip,bounds,enabled,false,hc,on_wine_);
        const char* details[]={
            private_chat_ ? "Switch back to your room draft. This does not send your private text to anyone." :
                "Type a message, then press Enter to send it to everyone in the room. When offline, you can connect first.",
            "Send the room draft as a public thought. Join a room and type in the public message box first. Think is not private.",
            "Send the room draft as a public action. Join a room and type in the public message box first.",
            private_chat_ && target ? "Send the private draft only to the member named beside the message box. Check the recipient before sending." :
                "Choose a member to start a private message. You need another person in the room."
        };
        explain(bounds,tip,details[icon-Say],enabled);
        if (gui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tool_status=tip;
        return hit;
    };
    const bool typed=!input.empty();
    bool say=button(Say,private_chat_?"Return to room draft":"Say (Enter)",private_chat_ || typed) || say_command;
    bool think=button(Think,"Think (Ctrl+T)",!private_chat_ && joined && typed);
    bool action=button(Action,"Emote (Ctrl+E)",!private_chat_ && joined && typed);
    bool send_private=button(Whisper,private_chat_ && target?"Whisper (Ctrl+W)":"Choose a member (Ctrl+W)",
                             joined && (private_chat_ && target ? typed : !people.empty()))
                       || whisper_command;
    if (say && private_chat_) {
        private_chat_=false;
        focus_chat_=true;
    } else if (send_private && (!private_chat_ || !target)) {
        find_member();
    } else if (say || send_private || submit || action || think) {
        if (!typed) focus_chat_=true;
        else if (private_chat_) {
            if (target && cb.on_send_whisper) {
                cb.on_send_whisper(whisper_target_,input.take());
                focus_chat_=true;
            }
        } else if (!joined && input.text()[0]!='/') {       // nobody would hear it, so the draft stays
            if (joining || connecting) focus_chat_=true;
            else enter();
        } else send_public(action,think);
    }
    gui::End();

    const auto count=joined ? people.size()+1 : 1u;
    if (ask_help) gui::OpenPopup(context_title);
    if (ask_help || inspecting) {
        explain(layout.transcript,"Conversation","Use F6 to read recent messages with the arrow keys and Page Up or Page Down. Press End to follow new messages.");
        explain({list.x,list.y,list.w,list.h-photo},"Members","Select a person to start a private draft. Select yourself to return to the public draft. Ctrl+F finds people who share their position.");
        explain({list.x,list.y+list.h-photo,list.w,photo},"Your portrait","Click to choose an avatar. Preview its gestures privately before accepting it. Everyone needs matching artwork.");
        explain({compose.x,compose.y,icons-compose.x,compose.h},"Message box","Press Enter to start typing. Check the recipient before sending. The room and private drafts are separate.");
        explain(world,"World","Use the arrow keys to walk, drag with the right mouse button to look around and click a portal to travel. Ctrl+G returns to the entrance.");
        dialog_size(398,166);
        gui::PushStyleColor(ImGuiCol_ModalWindowDimBg,ImVec4(0,0,0,.06f));
        gui::PushStyleColor(ImGuiCol_PopupBg,chrome);
        if (gui::BeginPopupModal(context_title,nullptr,
                                 ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoMove)) {
            explain_controls(targets,help_target_,hc);
            gui::EndPopup();
        }
        gui::PopStyleColor(2);
    }
    if (status_bar_) {
        const auto status=layout.status;
        panel("##status",status,chrome);
        std::string info = joined ? "Now chatting in "+irc.channel()+" on "+irc.server()+"." :
            (irc.is_connected()?"Connected to "+irc.server(): "You are currently offline.");
        if (!tool_status.empty()) info=tool_status;
        else if (connecting) info="Connecting to "+irc.server()+"...  Room > Cancel Connect to stop.";
        else if (joining) info="Entering the room...";
        else if (transcript_.focused) info="History   Up/Down, Page Up/Down, Home/End. F6 to type.";
        else if (!hovered.empty()) info=hovered;
        else if (ignoring) info="Ignoring "+whisper_target_+". Alt+M, I restores incoming messages.";
        else if (private_chat_) info=target?"Whispering to "+whisper_target_+"   (Say returns to the room)":
            "Member unavailable. Click Say to return to the room.";
        const auto members=layout.member_field(count, [](const std::string& label) {
            return gui::CalcTextSize(label.c_str()).x;
        });
        const int split_at=members.left;
        auto field=[&](int start, int end, const std::string& label) {
            auto* d=gui::GetWindowDrawList();
            if (hc) bevel(d,{start,status.y+2,end-start,status.h-2},true);
            else {
                const auto edge=on_wine_ ? IM_COL32(174,174,174,255) : IM_COL32(160,160,160,255);
                if (start==0)
                    d->AddRectFilled(pos(end,status.y+2),pos(end+1,height),edge);
                else if (end==split_at) {
                    const auto a=pos(start+px(4),status.y+2), b=pos(end+px(2),height);
                    d->AddRectFilled(a,b,private_chat_ ? chrome : paper);
                    d->AddRect(a,b,edge);
                }
            }
            d->PushClipRect(pos(start,status.y),pos(end,height),true);
            const int indent=start ? std::min(px(7),std::max(2,end-start-int(std::ceil(gui::CalcTextSize(label.c_str()).x))-1)) : px(3);
            d->AddText(pos(start+indent,status.y+px(4)),fg,label.c_str());
            d->PopClipRect();
        };
        field(0,split_at-px(98),shown(info));
        field(split_at-px(98),split_at,private_chat_?"Private":"");
        field(members.left,members.right,members.text);
        gui::End();
    }

    // Dialog 251 in V-Chat 2.0.0.220 measures 296 x 245 below its title bar.
    constexpr const char* room_title="Enter or Create Room";
    if (show_enter_room_ && !gui::IsPopupOpen(room_title)) gui::OpenPopup(room_title);
    if (show_enter_room_ || gui::IsPopupOpen(room_title)) {
        dialog_size(296,267);
        gui::PushStyleColor(ImGuiCol_PopupBg,chrome);
        if (gui::BeginPopupModal(room_title,&show_enter_room_,
                                 ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings)) {
            const float top=gui::GetFrameHeight();
            auto at=[&](float x,float y){gui::SetCursorPos({float(px(x)),top+px(y)});};
            at(24,13);
            gui::PushTextWrapPos(float(px(274)));
            gui::TextWrapped("Type the name of a room on %s. If there is none, a new one is made.",irc.server().c_str());
            gui::PopTextWrapPos();
            const auto origin=gui::GetWindowPos();
            bevel(gui::GetWindowDrawList(),{int(origin.x)+px(32),int(origin.y+top)+px(59),px(230),px(124)},true);
            at(51,75);
            gui::TextUnformatted("Room name:");

            // Never offer another server's history or silently truncate a name.
            std::vector<std::string> history;
            for (auto i=visits_.destinations.rbegin();i!=visits_.destinations.rend();++i)
                if (i->size()<sizeof(room_name_) && std::find(history.begin(),history.end(),*i)==history.end())
                    history.push_back(*i);
            at(51,93);
            if (room_refocus_ || gui::IsKeyChordPressed(ImGuiMod_Alt|ImGuiKey_R))
                gui::SetKeyboardFocusHere();
            room_refocus_=false;
            gui::SetNextItemWidth(px(190)-gui::GetFrameHeight());
            bool enter_pressed=gui::InputText("##roomname",room_name_,sizeof(room_name_),
                ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll|
                ImGuiInputTextFlags_CallbackHistory, [](ImGuiInputTextCallbackData* data) {
                    const auto& names=*static_cast<const std::vector<std::string>*>(data->UserData);
                    if (names.empty()) return 0;
                    const bool next=data->EventKey==ImGuiKey_DownArrow;
                    const auto current=std::find(names.begin(),names.end(),data->Buf);
                    const auto index=current==names.end() ? (next ? 0 : names.size()-1) :
                        (std::size_t(current-names.begin())+(next ? 1 : names.size()-1))%names.size();
                    data->DeleteChars(0,data->BufTextLen);
                    data->InsertChars(0,names[index].c_str());
                    data->SelectAll();
                    return 0;
                },&history);
            const std::string value=room_name_, room_password=room_key_;
            const bool prefix=value.size()==1 && value.find_first_of("#&%+")==0;
            const bool invalid=(!value.empty() && !text::is_irc_word(value)) ||
                               (!room_password.empty() && !text::is_irc_word(room_password));
            const bool valid=!value.empty() && !prefix && !invalid;
            gui::SameLine(0,0);
            gui::BeginDisabled(history.empty());
            gui::SetNextWindowSizeConstraints({float(px(190)),0},{float(px(255)),float(px(135))});
            if (gui::BeginCombo("##visited",nullptr,ImGuiComboFlags_NoPreview|ImGuiComboFlags_PopupAlignLeft)) {
                for (int i=0;i<int(history.size());++i) {
                    const auto& name=history[i];
                    gui::PushID(i);
                    if (row(name,name==value)) {
                        SDL_strlcpy(room_name_,name.c_str(),sizeof(room_name_));
                        room_refocus_=true;
                    }
                    gui::PopID();
                }
                gui::EndCombo();
            }
            gui::EndDisabled();
            at(51,129);
            gui::TextUnformatted("Password, if it has one:");
            at(51,147);
            gui::SetNextItemWidth(float(px(190)));
            enter_pressed|=gui::InputText("##roomkey",room_key_,sizeof(room_key_),
                                          ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_Password);
            if (enter_pressed && !valid) room_refocus_=true;
            if (prefix || invalid) {
                at(32,188);
                gui::TextUnformatted(prefix?"Add a name after the prefix.":"Remove spaces and commas.");
            }
            at(59,211);
            gui::BeginDisabled(!valid);
            const bool ok=gui::Button("OK",pos(px(75),px(23)));
            gui::EndDisabled();
            at(162,211);
            const bool cancel=gui::Button("Cancel",pos(px(75),px(23))) ||
                (gui::IsWindowFocused() && gui::IsKeyPressed(ImGuiKey_Escape,false));
            if (!cancel && valid && (ok || enter_pressed) && cb.on_join_channel) {
                cb.on_join_channel(room_password.empty()?value:value+" "+room_password);
                show_enter_room_=false;
            }
            if (cancel || !show_enter_room_) {
                show_enter_room_=false;
                gui::CloseCurrentPopup();
            }
            gui::EndPopup();
        }
        gui::PopStyleColor();
    }
    if (show_room_list_) {
        dialog_size(356,256);
        if (gui::Begin("Room List",&show_room_list_)) {
            dialog_focus(show_room_list_);
            gui::TextWrapped("Visited on %s",scope.c_str());
            if (gui::Button("Enter / Create Room...")) {
                show_room_list_=false;
                enter();
            }
            gui::Separator();
            for (int i=int(visits_.destinations.size())-1;i>=0;--i) {
                const auto& name=visits_.destinations[i];
                gui::PushID(i);
                if (row(name,i==visits_.current)) {
                    visit(i);
                    show_room_list_=false;
                }
                gui::PopID();
            }
        }
        gui::End();
    }
    if (show_profile_) {
        dialog_size(306,192);
        if (gui::Begin("Member Profile",&show_profile_)) {
            dialog_focus(show_profile_);
            const auto it=std::find_if(people.begin(),people.end(),[&](const auto& m){return m.nick==profile_nick_;});
            gui::TextWrapped("Nickname: %s",shown(profile_nick_).c_str());
            gui::Separator();
            if (it==people.end()) gui::TextUnformatted("No longer in this room.");
            else {
                gui::Text("Client: %s",it->uses_vchat?"V-Chat compatible":"Spectator");
                gui::TextWrapped("Avatar: %s",it->avatar_private?"Private":
                                 it->avatar_file.empty()?"Not shared":shown(it->avatar_file).c_str());
                gui::Text("Position: %s",it->place?"Shared":"Not shared");
                if (!it->last_gesture.empty()) gui::TextWrapped("Last gesture: %s",it->last_gesture.c_str());
            }
            if (gui::Button("Close")) show_profile_=false;
        }
        gui::End();
    }
    if (show_properties_) {
        dialog_size(390,250);
        if (gui::Begin("Room Properties",&show_properties_)) {
            dialog_focus(show_properties_);
            gui::Text("World: %s",scene.loaded()?shown(scene.name()).c_str():"None");
            if (scene.folder()) {
                gui::TextWrapped("%s",shown(scene.folder()->folder()).c_str());
                const auto ep=scene.folder()->entry_viewpoint();
                gui::Text("Entry: %.2f, %.2f, %.2f",ep.x,ep.y,ep.z);
                gui::Text("Links: %d",int(scene.hotlinks().size()));
            }
            gui::Separator();
            if (connected) {
                gui::TextWrapped("Server: %s",scope.c_str());
                if (joined) {
                    gui::Text("Room: %s",shown(irc.channel()).c_str());
                    gui::Text("Members: %d",int(count));
                }
            } else gui::TextUnformatted("Offline");
            if (gui::Button("Close")) show_properties_=false;
        }
        gui::End();
    }
    if (show_find_member_) {
        dialog_size(335,270);
        if (gui::Begin(move_to_member_?"Find Member":"Whisper",&show_find_member_)) {
            dialog_focus(show_find_member_);
            if (gui::IsWindowAppearing()) gui::SetKeyboardFocusHere();
            gui::SetNextItemWidth(-1);
            int step=0;
            const bool choose=gui::InputTextWithHint("##name","Find by nickname",member_filter_,
                sizeof(member_filter_),ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory,
                [](ImGuiInputTextCallbackData* data) {
                    *static_cast<int*>(data->UserData)=data->EventKey==ImGuiKey_UpArrow ? -1 : 1;
                    return 0;
                },&step);
            if (gui::IsItemEdited()) member_choice_.clear();
            const auto filter=vchat::letters::lower(member_filter_);
            // Keep the selection by name as people arrive, leave and move.
            // Enter must use the newest position, never a stale row index.
            std::vector<const RemoteMember*> matches;
            int selected=-1, first=-1, exact=-1;
            auto eligible=[&](const RemoteMember& m) { return !move_to_member_ || m.place.has_value(); };
            for (const auto& person:people) {
                const auto nick=vchat::letters::lower(person.nick);
                if (nick.find(filter)==std::string::npos) continue;
                const int index=int(matches.size());
                matches.push_back(&person);
                if (eligible(person)) {
                    if (first<0) first=index;
                    if (nick==filter) exact=index;
                    if (person.nick==member_choice_) selected=index;
                }
            }
            if (member_choice_.empty()) selected=exact>=0 ? exact : first;
            if (step) {
                const int from=selected<0 && step<0 ? int(matches.size()) : selected;
                for (int i=from+step;i>=0 && i<int(matches.size());i+=step)
                    if (eligible(*matches[i])) { selected=i; break; }
            }
            const bool changed=selected>=0 && member_choice_!=matches[selected]->nick;
            if (changed) member_choice_=matches[selected]->nick;
            if (choose && selected<0) gui::SetKeyboardFocusHere(-1);
            gui::TextWrapped("Use Up and Down to select a member, then press Enter.");
            gui::Separator();
            bool clicked=false;
            if (gui::BeginChild("##matches",{0,-gui::GetFrameHeightWithSpacing()})) {
                if (matches.empty()) gui::TextDisabled(people.empty()?"No other members in this room.":"No matching nicknames.");
                for (int i=0;i<int(matches.size());++i) {
                    const auto& person=*matches[i];
                    if (!eligible(person)) {
                        gui::TextDisabled("%s (no position)",shown(person.nick).c_str());
                        continue;
                    }
                    gui::PushID(i);
                    if (row(person.nick,i==selected)) { selected=i; clicked=true; }
                    gui::PopID();
                    if (changed && i==selected) gui::SetScrollHereY();
                }
            }
            gui::EndChild();
            gui::BeginDisabled(selected<0);
            if ((gui::Button(move_to_member_?"Move toward":"Whisper") || choose || clicked) &&
                show_find_member_ && selected>=0) {
                const auto& person=*matches[selected];
                if (!move_to_member_) whisper(person.nick);
                else if (cb.on_find_member) cb.on_find_member(person);
                show_find_member_=false;
            }
            gui::EndDisabled();
            gui::SameLine();
            if (gui::Button("Cancel")) show_find_member_=false;
        }
        gui::End();
    }
    if (show_help_) {
        dialog_size(412,315);
        if (gui::Begin("Using OpenVChat",&show_help_)) {
            dialog_focus(show_help_);
            gui::TextWrapped("Open a local world from Room or press Ctrl+R to join a conversation. Move with the arrow keys, right-drag to look around and click a portal to use it.");
            gui::Separator();
            gui::TextWrapped("Ctrl+O switches to Overview. Ctrl+G returns you to the entry point.");
            gui::TextWrapped("Ctrl+F finds members who share a position. Type a name, use Up or Down and press Enter to move closer.");
            gui::Separator();
            gui::TextWrapped("Press Enter to type and Enter again to speak. Ctrl+. opens the emoji. Ctrl+E sends the draft as an emote. Ctrl+T sends a thought to the room. Click a name or use Ctrl+W to whisper. Select yourself or click Say to return to the room.");
            gui::Separator();
            gui::TextWrapped("Click your picture to change avatar. Ctrl+1 through Ctrl+7 preview gestures offline and send them when connected.");
        }
        gui::End();
    }
    if (show_about_) {
        dialog_size(350,155);
        if (gui::Begin("About OpenVChat",&show_about_)) {
            dialog_focus(show_about_);
            gui::TextUnformatted("OpenVChat  /  Classic");
            gui::TextWrapped("An independent client compatible with Microsoft V-Chat 2.0 worlds and avatars.");
            gui::Text("SDL %d.%d.%d  /  Dear ImGui %s",SDL_MAJOR_VERSION,SDL_MINOR_VERSION,SDL_MICRO_VERSION,IMGUI_VERSION);
            if (gui::Button("OK")) show_about_=false;
        }
        gui::End();
    }
}

// The dialogs of both windows ----------------------------------------------------------------------------

void ClientUi::shared_dialogs(ClientConfig& cfg, const WorldScene& scene, const IrcSession& irc, const UiCallbacks& cb) {
    if (!irc.is_connected()) show_motd_=false;
    if (nickname_online_!=irc.is_connected()) show_nickname_=false;
    if (show_motd_) motd_dialog(irc,cb);
    if (show_nickname_) nickname_dialog(cfg,irc,cb);
    if (show_avatar_) select_avatar_dialog(cfg,scene,cb);
    if (!show_avatar_) chooser_.reset();
    custom_avatar_dialog(cfg,scene,cb);
}

void ClientUi::motd_dialog(const IrcSession& irc, const UiCallbacks& cb) {
    dialog_size(450,308);
    if (gui::Begin("Message of the Day",&show_motd_)) {
        dialog_focus(show_motd_);
        const auto notice=irc.message_of_the_day();
        using State=MessageOfTheDay::State;
        gui::TextWrapped("%s  /  %d",irc.server().c_str(),irc.port());
        const float pad=gui::GetFrameHeightWithSpacing()+gui::GetStyle().ItemSpacing.y;
        if (gui::BeginChild("##notice",{0,-pad},ImGuiChildFlags_Borders)) {
            gui::PushTextWrapPos(0);
            if (!notice.heading.empty()) gui::TextUnformatted(shown(notice.heading).c_str());
            if (notice.lines) gui::TextUnformatted(shown(notice.text).c_str());
            if (notice.truncated) gui::TextUnformatted("Some lines were omitted because the notice is too long.");
            if (notice.state==State::Waiting) gui::TextUnformatted("This server has not sent a notice. Choose Refresh to request it.");
            if (notice.state==State::Receiving) gui::TextDisabled("Receiving notice...");
            if (notice.state==State::Missing) gui::TextUnformatted("The server has no message of the day.");
            if (notice.state==State::Complete && !notice.lines) gui::TextUnformatted("The notice is empty.");
            if (!notice.footer.empty()) {
                gui::Separator();
                gui::TextUnformatted(shown(notice.footer).c_str());
            }
            gui::PopTextWrapPos();
        }
        gui::EndChild();
        if (gui::Button("Refresh")) motd_request_failed_=!cb.on_request_motd || !cb.on_request_motd();
        gui::SameLine();
        if (gui::Button("Close")) show_motd_=false;
        if (motd_request_failed_) { gui::SameLine(); gui::TextUnformatted("Could not send request."); }
    }
    gui::End();
    if (!show_motd_) motd_request_failed_=false;
}

void ClientUi::ask_nickname(const ClientConfig& cfg, const IrcSession& irc) {
    nickname_online_=irc.is_connected();
    nickname_failed_=false;
    SDL_strlcpy(nickname_,(nickname_online_?irc.nick():cfg.nick).c_str(),sizeof(nickname_));
    show_nickname_=true;
}

void ClientUi::nickname_dialog(ClientConfig& cfg, const IrcSession& irc, const UiCallbacks& cb) {
    const bool connected=nickname_online_;
    dialog_size(380,240);
    if (gui::Begin("Change Profile",&show_nickname_)) {
        dialog_focus(show_nickname_);
        const auto current=connected ? irc.nick() : cfg.nick;
        if (connected) gui::TextWrapped("Nickname on %s",irc.server().c_str());
        else gui::TextUnformatted("Nickname for the next connection");
        if (gui::IsWindowAppearing()) gui::SetKeyboardFocusHere();
        gui::SetNextItemWidth(-1);
        const bool submit_name=gui::InputText("##nickname",nickname_,sizeof(nickname_),
            ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
        const bool changed=current!=nickname_;
        const bool valid=IrcSession::valid_nickname(nickname_);
        if (!valid) gui::TextWrapped("A nickname cannot have spaces or commas in it, or begin with #.");
        else if (nickname_failed_) gui::TextWrapped("Could not send the nickname change.");
        else if (connected) gui::TextWrapped("Changes your public nickname for this connection if the server accepts it.");
        else gui::TextWrapped("This is the name the Connect dialog will use.");
        gui::Separator();
        gui::TextWrapped("Avatar: %s",shown(cfg.avatar).c_str());
        gui::BeginDisabled(changed);
        if (gui::Button("Select Avatar...")) { show_nickname_=false; show_avatar_=true; }
        gui::EndDisabled();
        gui::Separator();
        gui::BeginDisabled(!valid || !changed);
        const bool apply=gui::Button(connected ? "Change Nickname" : "Save Nickname");
        gui::EndDisabled();
        if (show_nickname_ && valid && changed && (submit_name || apply)) {
            if (connected) {
                nickname_failed_=!cb.on_change_nick || !cb.on_change_nick(nickname_);
                if (!nickname_failed_) show_nickname_=false;
            } else {
                cfg.nick=nickname_;
                SDL_strlcpy(nick_buf_,nickname_,sizeof(nick_buf_));
                if (cb.on_save_settings) cb.on_save_settings();
                show_nickname_=false;
            }
        }
        gui::SameLine();
        if (gui::Button("Cancel")) show_nickname_=false;
    }
    gui::End();
}

} // namespace openvchat
#else
namespace openvchat {
void ClientUi::preview_gesture(const std::string&) {}
void ClientUi::offer_custom_avatar(const char*) {}
}
#endif
