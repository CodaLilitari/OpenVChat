// OpenVChat SDL3 Client — typing in a browser: input methods, emoji panels, pasting and copying.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "web_text.hpp"

#if defined(__EMSCRIPTEN__) && defined(OPENVCHAT_HAS_IMGUI)

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>
#include <emscripten.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <deque>
#include <memory>

namespace {

std::deque<std::string> arrived;        // what the page's field got and ImGui has not taken yet

Uint32 typed_event() {
    static const Uint32 type = SDL_RegisterEvents(1);
    return type;
}

void hold(bool ctrl, bool shift, bool alt, bool super) {
    ImGuiIO& io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, ctrl);
    io.AddKeyEvent(ImGuiMod_Shift, shift);
    io.AddKeyEvent(ImGuiMod_Alt, alt);
    io.AddKeyEvent(ImGuiMod_Super, super);
}

} // namespace

// The keys wait in SDL's queue for the next frame, which can take a while on a slow computer. This waits
// with them, or it would come before the letters that were typed first.
extern "C" EMSCRIPTEN_KEEPALIVE void openvchat_typed(const char* utf8) {
    auto text = std::make_unique<std::string>(utf8);
    SDL_Event event{};
    event.type = typed_event();
    event.user.data1 = text.get();
    if (SDL_PushEvent(&event)) text.release();
}

EM_JS_DEPS(web_text, "$ccall,$UTF8ToString");

EM_JS(void, web_text_follow, (int typing, double x, double y, double height), {
    let field = Module.textField;
    if (!field && typing) {
        field = Module.textField = document.createElement('textarea');
        field.setAttribute('aria-label', 'Text field');
        field.autocomplete = 'off';
        field.spellcheck = false;
        field.style.cssText = 'position:fixed;width:16em;margin:0;padding:0 2px;border:0;resize:none;overflow:hidden;' +
            'pointer-events:none;opacity:0;background:#1e2f4b;color:#fff;font-family:system-ui,sans-serif';
        document.body.append(field);
        const take = () => {
            if (field.value) ccall('openvchat_typed', null, ['string'], [field.value.slice(0, 4000)]);
            field.value = "";
            field.style.opacity = 0;
        };
        field.addEventListener('input', (e) => e.isComposing || take());
        field.addEventListener('compositionstart', () => { field.style.opacity = 1; });
        field.addEventListener('compositionend', take);
        // Keys that the browser has to see and SDL must not: it would stop a paste, and Enter would send
        // the line when it only chooses a word.
        window.addEventListener('keydown', (e) => {
            const pasting = (e.ctrlKey || e.metaKey) && e.code == 'KeyV';
            if (e.target == field && (e.isComposing || e.keyCode == 229 || pasting)) e.stopImmediatePropagation();
        }, true);
    }
    if (typing) {
        const canvas = Module.canvas.getBoundingClientRect();
        field.style.left = canvas.left + x + 'px';
        field.style.top = canvas.top + y + 'px';
        field.style.height = height + 'px';
        field.style.fontSize = height * 0.75 + 'px';
        if (document.activeElement != field) field.focus({preventScroll: true});
        field.unused = 0;
    } else if (field && ++field.unused == 10) {     // after Enter, the chat has the keyboard again in no time
        field.blur();
    }
});

EM_JS(void, web_text_copy, (const char* text), {
    if (navigator.clipboard) navigator.clipboard.writeText(UTF8ToString(text)).catch(() => {});
});

namespace openvchat::web_text {

void begin() {
    ImGui::GetPlatformIO().Platform_GetClipboardTextFn = [](ImGuiContext*) {
        static std::string now;
        now = arrived.empty() ? "" : arrived.front();
        if (!arrived.empty()) arrived.pop_front();
        return now.c_str();
    };
}

// All of it is pasted, as with Ctrl+V: letters one by one ImGui would ignore while Ctrl is held, and it
// still is when somebody has just pressed that.
bool take(const SDL_Event& event) {
    if (event.type != typed_event()) return false;
    const std::unique_ptr<std::string> text(static_cast<std::string*>(event.user.data1));
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput) return true;
    arrived.push_back(*text);
    hold(true, false, false, false);
    io.AddKeyEvent(ImGuiKey_V, true);
    io.AddKeyEvent(ImGuiKey_V, false);
    const SDL_Keymod held = SDL_GetModState();
    hold(held & SDL_KMOD_CTRL, held & SDL_KMOD_SHIFT, held & SDL_KMOD_ALT, held & SDL_KMOD_GUI);
    return true;
}

void follow() {
    if (!ImGui::GetIO().WantTextInput) arrived.clear();
    const ImGuiPlatformImeData& at = ImGui::GetCurrentContext()->PlatformImeData;
    web_text_follow(ImGui::GetIO().WantTextInput, at.InputPos.x, at.InputPos.y, at.InputLineHeight);
}

void copy(const std::string& utf8) { web_text_copy(utf8.c_str()); }

} // namespace openvchat::web_text

#endif
