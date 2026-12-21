// OpenVChat SDL3 Client — sound.htm MediaGraph parser and SDL3 WAV audio playback.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "audio.hpp"

#include "vchat/binary.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <queue>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

std::string upper_ascii(const std::string& s) {
    std::string out = s;
    for (char& ch : out) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    return out;
}

std::string trim_ws(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// Extract attribute value from an HTML tag (case-insensitive attr name, quoted or unquoted value).
std::string extract_attr(const std::string& tag, const std::string& attr_lower) {
    const std::string low = vchat::ascii_lower(tag);
    size_t pos = 0;
    while ((pos = low.find(attr_lower, pos)) != std::string::npos) {
        const bool start_ok = (pos == 0 || std::isspace(static_cast<unsigned char>(low[pos - 1])));
        size_t p = pos + attr_lower.size();
        while (p < low.size() && std::isspace(static_cast<unsigned char>(low[p]))) ++p;
        if (!start_ok || p >= low.size() || low[p] != '=') {
            pos += attr_lower.size();
            continue;
        }
        ++p;
        while (p < tag.size() && std::isspace(static_cast<unsigned char>(tag[p]))) ++p;
        if (p >= tag.size()) return {};
        if (tag[p] == '"' || tag[p] == '\'') {
            const char q = tag[p++];
            const size_t end = tag.find(q, p);
            return (end == std::string::npos) ? tag.substr(p) : tag.substr(p, end - p);
        }
        size_t end = p;
        while (end < tag.size() && !std::isspace(static_cast<unsigned char>(tag[end])) && tag[end] != '>') {
            ++end;
        }
        return tag.substr(p, end - p);
    }
    return {};
}

std::string normalize_event_key(const std::string& channel_name) {
    const std::string up = upper_ascii(channel_name);
    for (const char* ev : {"BACKGND", "COLLIDE", "ENTRY", "EXIT", "PORTAL", "TRANSITION"}) {
        if (up.rfind(ev, 0) == 0) {
            return std::string(ev);
        }
    }
    return up;
}

struct GraphNode {
    int id = 0;
    std::string type;  // Channel, URLWav, Loop, Mix
    std::string name;
    std::string url;
    int iterations = 1;
};

} // namespace

SoundGraph SoundGraph::parse_sound_htm(const std::string& html) {
    std::unordered_map<int, GraphNode> nodes;
    std::unordered_map<int, std::vector<int>> adj;

    size_t pos = 0;
    while ((pos = html.find('<', pos)) != std::string::npos) {
        const size_t end = html.find('>', pos + 1);
        if (end == std::string::npos) break;
        const std::string tag = html.substr(pos + 1, end - pos - 1);
        pos = end + 1;

        const std::string low_tag = vchat::ascii_lower(trim_ws(tag));
        if (low_tag.rfind("param", 0) != 0) continue;

        const std::string pname = trim_ws(extract_attr(tag, "name"));
        const std::string pval = trim_ws(extract_attr(tag, "value"));
        if (pname.empty() || pval.empty()) continue;

        const std::string low_name = vchat::ascii_lower(pname);
        if (low_name.rfind("nodes(", 0) == 0) {
            const int id = std::atoi(pname.c_str() + 6);
            GraphNode node;
            node.id = id;
            std::istringstream ss(pval);
            std::string part;
            bool first = true;
            while (std::getline(ss, part, ',')) {
                part = trim_ws(part);
                if (first) {
                    node.type = vchat::ascii_lower(part);
                    first = false;
                } else {
                    const size_t colon = part.find(':');
                    if (colon == std::string::npos) continue;
                    const std::string k = vchat::ascii_lower(trim_ws(part.substr(0, colon)));
                    const std::string v = trim_ws(part.substr(colon + 1));
                    if (k == "name") node.name = v;
                    else if (k == "url") node.url = v;
                    else if (k == "iterations") node.iterations = std::atoi(v.c_str());
                }
            }
            if (id > 0) nodes[id] = std::move(node);
        } else if (low_name.rfind("connections(", 0) == 0) {
            // Format: "a:pin-b:pin"
            const size_t dash = pval.find('-');
            if (dash == std::string::npos) continue;
            const int a = std::atoi(pval.substr(0, dash).c_str());
            const int b = std::atoi(pval.substr(dash + 1).c_str());
            if (a > 0 && b > 0) {
                adj[a].push_back(b);
                adj[b].push_back(a);
            }
        }
    }

    SoundGraph graph;
    for (const auto& [id, node] : nodes) {
        if (node.type != "channel") continue;
        const std::string ev_key = normalize_event_key(node.name);
        // BFS from this Channel node to find all reachable URLWav nodes and whether a Loop sits on the path.
        std::queue<std::pair<int, bool>> q;
        std::set<int> visited;
        q.push({id, false});
        visited.insert(id);
        while (!q.empty()) {
            const auto [cur, looping] = q.front();
            q.pop();
            auto it = adj.find(cur);
            if (it == adj.end()) continue;
            for (int nxt : it->second) {
                if (visited.count(nxt)) continue;
                visited.insert(nxt);
                auto nit = nodes.find(nxt);
                if (nit == nodes.end()) continue;
                const auto& nn = nit->second;
                if (nn.type == "channel") continue;  // Never cross into another Channel
                const bool next_loop = looping || (nn.type == "loop" && nn.iterations != 1);
                if (nn.type == "urlwav" && !nn.url.empty()) {
                    graph.events[ev_key].push_back(SoundTrackSpec{nn.url, next_loop});
                } else {
                    q.push({nxt, next_loop});
                }
            }
        }
    }
    return graph;
}

SoundGraph SoundGraph::load_for_world(const vchat::worldfolder::WorldFolder& wf,
                                      const std::string& vchat_root) {
    if (auto htm = wf.resolve_sound("sound.htm")) {
        try {
            const auto bytes = vchat::read_file_bytes(*htm);
            return parse_sound_htm(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        } catch (const vchat::FormatError&) {}
    }
    if (!vchat_root.empty()) {
        if (auto shared = vchat::worldfolder::find_child_ci(vchat_root, "Shared")) {
            if (auto snd = vchat::worldfolder::find_child_ci(*shared, "Sounds")) {
                if (auto htm = vchat::worldfolder::find_child_ci(*snd, "sound.htm")) {
                    try {
                        const auto bytes = vchat::read_file_bytes(*htm);
                        return parse_sound_htm(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
                    } catch (const vchat::FormatError&) {}
                }
            }
        }
    }
    return SoundGraph{};
}

AudioEngine::~AudioEngine() {
    shutdown();
}

bool AudioEngine::init(bool headless) {
    headless_ = headless;
    if (headless_) {
        initialized_ = true;
        return true;
    }
    device_ = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
    if (device_ == 0) {
        // Non-fatal: headless or audio-less system still runs cleanly.
        initialized_ = false;
        return false;
    }
    SDL_ResumeAudioDevice(device_);
    initialized_ = true;
    return true;
}

void AudioEngine::shutdown() {
    stop_all();
    wav_cache_.clear();
    if (device_ != 0) {
        SDL_CloseAudioDevice(device_);
        device_ = 0;
    }
    initialized_ = false;
}

void AudioEngine::stop_all() {
    for (auto& v : voices_) {
        if (v.stream) {
            SDL_DestroyAudioStream(v.stream);
        }
    }
    voices_.clear();
}

void AudioEngine::load_world_sounds(const vchat::worldfolder::WorldFolder& wf,
                                    const std::string& vchat_root) {
    stop_all();
    resolved_paths_.clear();
    graph_ = SoundGraph::load_for_world(wf, vchat_root);

    for (const auto& [ev, tracks] : graph_.events) {
        for (const auto& tr : tracks) {
            std::optional<std::string> full = wf.resolve_sound(tr.url);
            if (!full && !vchat_root.empty()) {
                if (auto shared = vchat::worldfolder::find_child_ci(vchat_root, "Shared")) {
                    if (auto snd = vchat::worldfolder::find_child_ci(*shared, "Sounds")) {
                        full = vchat::worldfolder::find_child_ci(*snd, tr.url);
                    }
                }
            }
            if (full) {
                resolved_paths_[ev + "|" + tr.url].push_back(*full);
            }
        }
    }

    // Start looping background audio automatically on world entry.
    trigger("BACKGND");
}

const AudioEngine::LoadedWav* AudioEngine::load_wav(const std::string& full_path) {
    auto it = wav_cache_.find(full_path);
    if (it != wav_cache_.end()) {
        return &it->second;
    }
    SDL_AudioSpec spec{};
    Uint8* buf = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV(full_path.c_str(), &spec, &buf, &len)) {
        return nullptr;
    }
    LoadedWav wav;
    wav.spec = spec;
    wav.pcm.assign(buf, buf + len);
    SDL_free(buf);
    auto [inserted, _] = wav_cache_.emplace(full_path, std::move(wav));
    return &inserted->second;
}

void AudioEngine::start_voice(const std::string& full_path, bool loop) {
    // Muted, music still runs, silently, so that it is there when the sound comes back.
    if (!initialized_ || headless_ || device_ == 0 || (muted_ && !loop)) return;
    const LoadedWav* wav = load_wav(full_path);
    if (!wav || wav->pcm.empty()) return;

    SDL_AudioSpec dev_spec{};
    int sample_frames = 0;
    if (!SDL_GetAudioDeviceFormat(device_, &dev_spec, &sample_frames)) {
        dev_spec = wav->spec;
    }
    SDL_AudioStream* stream = SDL_CreateAudioStream(&wav->spec, &dev_spec);
    if (!stream) return;
    SDL_SetAudioStreamGain(stream, muted_ ? 0.0f : volume_);
    if (!SDL_BindAudioStream(device_, stream)) {
        SDL_DestroyAudioStream(stream);
        return;
    }
    SDL_PutAudioStreamData(stream, wav->pcm.data(), static_cast<int>(wav->pcm.size()));
    if (!loop) {
        SDL_FlushAudioStream(stream);
    }
    voices_.push_back(ActiveVoice{stream, full_path, loop});
}

void AudioEngine::trigger(const std::string& event_name) {
    const std::string key = normalize_event_key(event_name);
    auto it = graph_.events.find(key);
    if (it == graph_.events.end()) return;
    for (const auto& tr : it->second) {
        auto pit = resolved_paths_.find(key + "|" + tr.url);
        if (pit != resolved_paths_.end() && !pit->second.empty()) {
            start_voice(pit->second.front(), tr.loop);
        }
    }
}

void AudioEngine::update() {
    if (!initialized_ || headless_ || device_ == 0) return;
    for (auto it = voices_.begin(); it != voices_.end(); ) {
        const int queued = SDL_GetAudioStreamQueued(it->stream);
        if (it->loop) {
            if (queued < 32768) {
                auto wit = wav_cache_.find(it->wav_key);
                if (wit != wav_cache_.end() && !wit->second.pcm.empty()) {
                    SDL_PutAudioStreamData(it->stream, wit->second.pcm.data(),
                                           static_cast<int>(wit->second.pcm.size()));
                }
            }
            ++it;
        } else if (queued == 0) {
            SDL_DestroyAudioStream(it->stream);
            it = voices_.erase(it);
        } else {
            ++it;
        }
    }
}

void AudioEngine::set_volume(float vol) {
    volume_ = std::clamp(vol, 0.0f, 1.0f);
    for (auto& v : voices_) {
        if (v.stream) SDL_SetAudioStreamGain(v.stream, muted_ ? 0.0f : volume_);
    }
}

void AudioEngine::set_muted(bool muted) {
    muted_ = muted;
    for (auto& v : voices_) {
        if (v.stream) SDL_SetAudioStreamGain(v.stream, muted_ ? 0.0f : volume_);
    }
}

} // namespace openvchat
