// OpenVChat SDL3 Client — sound.htm MediaGraph parser and SDL3 WAV mixer.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include "vchat/worldfolder.hpp"

#include <SDL3/SDL_audio.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace openvchat {

struct SoundTrackSpec {
    std::string url;
    bool loop = false;
};

struct SoundGraph {
    // Event prefix (upper-case, e.g. "BACKGND", "COLLIDE", "ENTRY", "EXIT", "PORTAL") -> WAV tracks
    std::unordered_map<std::string, std::vector<SoundTrackSpec>> events;

    static SoundGraph parse_sound_htm(const std::string& html);
    static SoundGraph load_for_world(const vchat::worldfolder::WorldFolder& wf,
                                     const std::string& vchat_root);
};

class AudioEngine {
public:
    AudioEngine() = default;
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init(bool headless = false);
    void shutdown();

    void load_world_sounds(const vchat::worldfolder::WorldFolder& wf,
                           const std::string& vchat_root);
    void stop_all();

    // Event names: "BACKGND", "COLLIDE", "ENTRY", "EXIT", "PORTAL"
    void trigger(const std::string& event_name);

    // Must be called regularly on main thread to feed looping background tracks.
    void update();

    void set_volume(float vol);
    void set_muted(bool muted);
    float volume() const { return volume_; }
    bool muted() const { return muted_; }
    const SoundGraph& graph() const { return graph_; }

private:
    struct LoadedWav {
        SDL_AudioSpec spec{};
        std::vector<uint8_t> pcm;
    };
    struct ActiveVoice {
        SDL_AudioStream* stream = nullptr;
        std::string wav_key;
        bool loop = false;
    };

    const LoadedWav* load_wav(const std::string& full_path);
    void start_voice(const std::string& full_path, bool loop);

    SDL_AudioDeviceID device_ = 0;
    bool initialized_ = false;
    bool headless_ = false;
    float volume_ = 0.75f;
    bool muted_ = false;

    SoundGraph graph_;
    std::unordered_map<std::string, std::vector<std::string>> resolved_paths_;
    std::unordered_map<std::string, LoadedWav> wav_cache_;
    std::vector<ActiveVoice> voices_;
};

} // namespace openvchat
