// OpenVChat SDL3 Client — Accessibility: screen-reader announcements, TTS, and gesture narration.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace openvchat {

struct AccessibilitySettings {
    bool tts_enabled = false;
    bool announce_gestures = true;
    bool announce_arrivals = true;
    bool announce_world = true;
    bool high_contrast = false;
    float ui_scale = 1.0f;
    std::string transcript_path;  // Optional file receiving UTF-8 accessible announcements
};

struct AccessibleAnnouncement {
    uint64_t seq = 0;
    std::string category;  // "chat", "whisper", "gesture", "arrival", "world", "system"
    std::string text;
};

class AccessibilityManager {
public:
    AccessibilityManager() = default;
    ~AccessibilityManager();

    AccessibilityManager(const AccessibilityManager&) = delete;
    AccessibilityManager& operator=(const AccessibilityManager&) = delete;

    void init(const AccessibilitySettings& settings, bool headless);
    void shutdown();
    void update_settings(const AccessibilitySettings& settings);
    const AccessibilitySettings& settings() const { return settings_; }

    // Record an announcement into the screen-reader transcript (and speak if TTS is enabled).
    void announce(const std::string& category, const std::string& text, bool interrupt = false);

    void announce_chat(const std::string& nick, const std::string& text);
    void announce_whisper(const std::string& from_nick, const std::string& text);
    void announce_gesture(const std::string& nick, const std::string& gesture_words);
    void announce_arrival(const std::string& nick, bool joined);
    void announce_world(const std::string& world_name, size_t portal_count);
    void announce_system(const std::string& text);

    // Format a gesture word or name into human-readable accessible text.
    static std::string format_gesture_announcement(const std::string& nick,
                                                   const std::string& gesture_words);

    // Recent announcements for UI display, AgentBridge, and tests.
    std::vector<AccessibleAnnouncement> recent(size_t max_count = 50) const;
    uint64_t total_announced() const;

    // Platform TTS backend name ("SAPI", "say", "spd-say/espeak", "Web Speech API", "transcript-only").
    static const char* tts_backend_name();

private:
    void worker_loop();
    void speak_blocking(const std::string& text);
    void push_aria_live(const std::string& text);

    AccessibilitySettings settings_;
    bool headless_ = false;
    std::atomic<bool> running_{false};
    std::thread worker_;

    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<std::string> speak_queue_;
    std::deque<AccessibleAnnouncement> history_;
    uint64_t next_seq_ = 1;
};

} // namespace openvchat
