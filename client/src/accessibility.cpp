// OpenVChat SDL3 Client — Accessibility & cross-platform TTS implementation.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "accessibility.hpp"

#include "emoji.hpp"
#include "text.hpp"
#include "vchat/binary.hpp"

#include <algorithm>
#include <fstream>

#ifdef __EMSCRIPTEN__
#  include <emscripten.h>
#elif defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <objbase.h>
#  pragma warning(push, 0)
#  include <sapi.h>
#  pragma warning(pop)
#else
#  include <sys/types.h>
#  include <sys/wait.h>
#  include <unistd.h>
#endif

namespace openvchat {

namespace {

std::string sanitize_for_speech(const std::string& words) {
    std::string out;
    out.reserve(words.size());
    for (unsigned char c : words) {
        if (c == '\r' || c == '\n' || c == '\t') {
            out.push_back(' ');
        } else if (c >= 0x20 || c >= 0x80) {
            out.push_back(static_cast<char>(c));
        }
    }
    out = text::cut(text::valid_utf8(out), 400);
    // The speech programs would read "-f /some/file" as an option of theirs.
    if (!out.empty() && out[0] == '-') out.insert(out.begin(), ' ');
    return out;
}

#if defined(_WIN32) || defined(__APPLE__)
// The computer's usual voice skips letters that its language does not have, so others need one of their own.
struct Voice {
    const char* language;
    const wchar_t* windows;
    const char* mac;
};
constexpr Voice kVoices[] = {
    {"ru", L"Language=419", "Milena"}, {"uk", L"Language=422", "Lesya"}, {"be", L"Language=419", "Milena"},
    {"el", L"Language=408", "Melina"}, {"he", L"Language=40D", "Carmit"}, {"ar", L"Language=401", "Majed"},
    {"hi", L"Language=439", "Lekha"}, {"th", L"Language=41E", "Kanya"}, {"ja", L"Language=411", "Kyoko"},
    {"zh", L"Language=804", "Tingting"}, {"ko", L"Language=412", "Yuna"}};

const Voice* voice_for(const std::string& text) {
    const std::string language = text::language(text);
    for (const auto& v : kVoices) {
        if (language == v.language) return &v;
    }
    return nullptr;
}
#endif

#if !defined(__EMSCRIPTEN__) && !defined(_WIN32)
bool run_and_wait(std::vector<const char*> words) {
    words.push_back(nullptr);
    const pid_t pid = fork();
    if (pid == 0) {
        execvp(words[0], const_cast<char* const*>(words.data()));
        _exit(127);
    }
    int status = 0;
    return pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}
#endif

} // namespace

AccessibilityManager::~AccessibilityManager() {
    shutdown();
}

const char* AccessibilityManager::tts_backend_name() {
#ifdef __EMSCRIPTEN__
    return "Web Speech API + ARIA live";
#elif defined(_WIN32)
    return "Windows SAPI";
#elif defined(__APPLE__)
    return "macOS say";
#else
    return "spd-say / espeak-ng";
#endif
}

void AccessibilityManager::init(const AccessibilitySettings& settings, bool headless) {
    shutdown();
    {
        std::lock_guard<std::mutex> lk(mu_);
        settings_ = settings;
        headless_ = headless;
    }
#ifndef __EMSCRIPTEN__
    if (!headless_) {
        running_.store(true);
        worker_ = std::thread(&AccessibilityManager::worker_loop, this);
    }
#endif
}

void AccessibilityManager::shutdown() {
    if (running_.exchange(false)) {
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
    }
    std::lock_guard<std::mutex> lk(mu_);
    speak_queue_.clear();
}

void AccessibilityManager::update_settings(const AccessibilitySettings& settings) {
    std::lock_guard<std::mutex> lk(mu_);
    settings_ = settings;
    if (!settings_.tts_enabled) {
        speak_queue_.clear();
    }
}

std::string AccessibilityManager::format_gesture_announcement(const std::string& nick,
                                                              const std::string& gesture_words) {
    const std::string low = vchat::ascii_lower(gesture_words);
    std::string phrase = gesture_words;
    if (low == "wave") phrase = "waves";
    else if (low == "happy" || low == "smile") phrase = "smiles";
    else if (low == "flirt") phrase = "flirts";
    else if (low == "shrug") phrase = "shrugs";
    else if (low == "sad") phrase = "looks sad";
    else if (low == "angry") phrase = "is angry";
    else if (low == "silly") phrase = "does something silly";
    if (nick.empty()) return phrase;
    return nick + " " + phrase + ".";
}

void AccessibilityManager::announce(const std::string& category,
                                    const std::string& text,
                                    bool interrupt) {
    const std::string clean = sanitize_for_speech(text);
    if (clean.empty()) return;

    bool should_speak = false;
    std::string transcript_file;
    {
        std::lock_guard<std::mutex> lk(mu_);
        AccessibleAnnouncement a;
        a.seq = next_seq_++;
        a.category = category;
        a.text = clean;
        history_.push_back(std::move(a));
        while (history_.size() > 200) {
            history_.pop_front();
        }
        transcript_file = settings_.transcript_path;
        if (settings_.tts_enabled && !headless_) {
            should_speak = true;
            if (interrupt) {
                speak_queue_.clear();
            }
            if (speak_queue_.size() < 16) {
                speak_queue_.push_back(emoji::spoken(clean));
            }
        }
    }

    if (!transcript_file.empty()) {
        std::ofstream f(transcript_file, std::ios::app);
        if (f) {
            f << "[" << category << "] " << clean << "\n";
        }
    }

    push_aria_live(clean);

#ifdef __EMSCRIPTEN__
    if (should_speak) {
        speak_blocking(emoji::spoken(clean));
    }
#else
    if (should_speak) {
        cv_.notify_one();
    }
#endif
}

void AccessibilityManager::announce_chat(const std::string& nick, const std::string& text) {
    announce("chat", nick + " says: " + text);
}

void AccessibilityManager::announce_whisper(const std::string& from_nick, const std::string& text) {
    announce("whisper", "Whisper from " + from_nick + ": " + text);
}

void AccessibilityManager::announce_gesture(const std::string& nick, const std::string& gesture_words) {
    bool enabled = true;
    {
        std::lock_guard<std::mutex> lk(mu_);
        enabled = settings_.announce_gestures;
    }
    if (!enabled) return;
    announce("gesture", format_gesture_announcement(nick, gesture_words));
}

void AccessibilityManager::announce_arrival(const std::string& nick, bool joined) {
    bool enabled = true;
    {
        std::lock_guard<std::mutex> lk(mu_);
        enabled = settings_.announce_arrivals;
    }
    if (!enabled) return;
    announce("arrival", nick + (joined ? " entered the world." : " left the world."));
}

void AccessibilityManager::announce_world(const std::string& world_name, size_t portal_count) {
    bool enabled = true;
    {
        std::lock_guard<std::mutex> lk(mu_);
        enabled = settings_.announce_world;
    }
    if (!enabled) return;
    std::string msg = "Entered world " + world_name + ".";
    if (portal_count > 0) {
        msg += " " + std::to_string(portal_count) +
               (portal_count == 1 ? " portal available." : " portals available.");
    }
    announce("world", msg);
}

void AccessibilityManager::announce_system(const std::string& text) {
    announce("system", text);
}

std::vector<AccessibleAnnouncement> AccessibilityManager::recent(size_t max_count) const {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<AccessibleAnnouncement> out;
    const size_t n = history_.size();
    const size_t start = (n > max_count) ? (n - max_count) : 0;
    out.reserve(n - start);
    for (size_t i = start; i < n; ++i) {
        out.push_back(history_[i]);
    }
    return out;
}

uint64_t AccessibilityManager::total_announced() const {
    std::lock_guard<std::mutex> lk(mu_);
    return next_seq_ - 1;
}

void AccessibilityManager::push_aria_live(const std::string& text) {
#ifdef __EMSCRIPTEN__
    EM_ASM({
        // One line each: of two in the same moment, the second must not take the place of the first.
        var log = document.getElementById('openvchat-sr-live');
        if (log) {
            var line = document.createElement('p');
            line.textContent = UTF8ToString($0);
            log.append(line);
            while (log.childElementCount > 50) log.firstElementChild.remove();
        }
    }, text.c_str());
#else
    (void)text;
#endif
}

void AccessibilityManager::worker_loop() {
#if defined(_WIN32)
    HRESULT com_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
#endif
    while (running_.load()) {
        std::string next_line;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [&] { return !running_.load() || !speak_queue_.empty(); });
            if (!running_.load()) break;
            next_line = std::move(speak_queue_.front());
            speak_queue_.pop_front();
        }
        speak_blocking(next_line);
    }
#if defined(_WIN32)
    if (SUCCEEDED(com_hr)) {
        CoUninitialize();
    }
#endif
}

void AccessibilityManager::speak_blocking(const std::string& text) {
#ifdef __EMSCRIPTEN__
    EM_ASM({
        if (typeof window !== 'undefined' && window.speechSynthesis) {
            try {
                var u = new SpeechSynthesisUtterance(UTF8ToString($0));
                var language = UTF8ToString($1);
                if (language) u.lang = language;
                window.speechSynthesis.speak(u);
            } catch (e) {}
        }
    }, text.c_str(), text::language(text).c_str());
#elif defined(_WIN32)
    ISpVoice* voice = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL,
                                   IID_ISpVoice, reinterpret_cast<void**>(&voice))) &&
        voice) {
        const int wlen = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
        if (wlen > 0) {
            std::wstring wtext(static_cast<size_t>(wlen), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wtext.data(), wlen);
            ISpObjectTokenCategory* voices = nullptr;
            const Voice* wanted = voice_for(text);
            if (wanted && SUCCEEDED(CoCreateInstance(__uuidof(SpObjectTokenCategory), nullptr, CLSCTX_ALL,
                                                     __uuidof(ISpObjectTokenCategory),
                                                     reinterpret_cast<void**>(&voices))) && voices) {
                IEnumSpObjectTokens* fitting = nullptr;
                ISpObjectToken* one = nullptr;
                if (SUCCEEDED(voices->SetId(SPCAT_VOICES, FALSE)) &&
                    SUCCEEDED(voices->EnumTokens(wanted->windows, nullptr, &fitting)) && fitting) {
                    if (fitting->Next(1, &one, nullptr) == S_OK && one) {
                        voice->SetVoice(one);
                        one->Release();
                    }
                    fitting->Release();
                }
                voices->Release();
            }
            voice->Speak(wtext.c_str(), SPF_IS_NOT_XML, nullptr);
        }
        voice->Release();
    }
#elif defined(__APPLE__)
    const Voice* wanted = voice_for(text);
    if (!wanted || !run_and_wait({"say", "-v", wanted->mac, text.c_str()})) run_and_wait({"say", text.c_str()});
#else
    // Linux: Speech Dispatcher (Orca and the desktop's own screen reader), then espeak.
    const std::string language = text::language(text);
    const char* in = language.empty() ? "en" : language.c_str();
    const std::vector<std::vector<const char*>> ways = {
        {"spd-say", "--wait", "--language", in, text.c_str()},
        {"espeak-ng", "-v", in, text.c_str()},
        {"espeak", "-v", in, text.c_str()},
    };
    for (size_t i = 0; i < ways.size(); ++i) {
        std::vector<const char*> way = ways[i];
        if (language.empty()) way.erase(way.end() - 3, way.end() - 1);      // the voice the user has chosen
        if (run_and_wait(way)) break;
    }
#endif
}

} // namespace openvchat
