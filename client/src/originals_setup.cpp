// OpenVChat SDL3 Client — Shared V-Chat 2.0 config paths, auto-detection, SHA-256 verification, and archive import.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "originals_setup.hpp"

#include "vchat/binary.hpp"
#include "vchat/worldfolder.hpp"

#include <SDL3/SDL_filesystem.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#else
#  if !defined(__EMSCRIPTEN__)
#    include <sys/types.h>
#    include <sys/wait.h>
#    include <unistd.h>
#  endif
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace openvchat {

namespace {

const char* kCoreBinaries[] = {
    "vchat20.exe",
    "chatwrap.dll",
    "vcgfx20.dll",
    "vchathlp.dll",
    "vchcomp.dll",
    "vchpng.dll",
    "AvaWiz2.exe",
    "author11.exe",
};

#ifdef _WIN32
const char* kSystemInstallDlls[] = {
    "chatwrap.dll",
    "vcgfx20.dll",
    "vchathlp.dll",
    "vchcomp.dll",
    "vchpng.dll",
};
#endif

struct KnownHash {
    const char* sha256;
    const char* label;
};

const KnownHash kKnownHashes[] = {
    {"59e0752f968716fcdfe402a2a63632dfe7b62207ad3ef4f38fdbcc6243b5d412", "2.0.0.220 vchat20.exe"},
    {"3606f6445fed33f1d5d3f31c9bd6241fad8f22da318e8d602abe1417bcf23cb0", "2.0.0.220 chatwrap.dll"},
    {"727da5e0c86e2ea0b53924fcc9f1f42a3a9c649bb34d76166c6de63e981488da", "2.0.0.220 vcgfx20.dll"},
    {"8c865970c2cf6e3c8a87138d0bbf7490440aad836a2048cd1fed7e343548d9bd", "2.0.0.220 vchathlp.dll"},
    {"fb5d16fa6407356efad35a28d000c02eebf9c8a3843afbcd1977c675b3ac2b7d", "2.0.0.220 vchcomp.dll"},
    {"093421f1aa0336b8dab62ee4e567509fa04ba5fcbddab9433925393868705922", "2.0.0.220 vchpng.dll"},
    {"5d3b7e4cc40e36a7e4aca456681a6f9385a2d25ebd1564f9b90841b26db0bf13", "2.0.0.217 vchat20.exe"},
    {"3c030a287d583ce7022e16af1c84382f850b9b13119e122d8e64da99cbb86d53", "2.0.0.217 chatwrap.dll"},
    {"2cf069ad61055d90b9dbbeddbc376d2c93a4705e10b0d3eb6100b573341d410d", "2.0.0.217 vcgfx20.dll"},
    {"d608cac0a1d26cc47d619d9d5e43715b4dc98d7fea7562e5435ee5e596bbce91", "2.0.0.217 vchathlp.dll"},
    {"a85b5ce884cbb0700cdf80ef967b1aa20f489b3c6b70e88f5f6d5ec7071f7b08", "2.0.0.217 vchcomp.dll"},
    {"de5f115ca7af8acb72ecef275b26fcaf890b73f04ee9acb862ff6f7c9e340f4d", "2.0.0.217 vchpng.dll"},
    {"e6958424e83471522f230835bc89d0330d7f247c15f2f8f80c319da266d78d0a", "2.0.0.172 beta vchat20.exe"},
    {"8fc4c66700a57f5c35293a21dff426fcdc02dae22a85c3650c79a25446a63821", "2.0.0.172 beta chatwrap.dll"},
    {"88499654d80333744eaf8b613da805b561beddffc6f491fa754370476f8768a1", "2.0.0.172 beta vcgfx20.dll"},
    {"6160b7efb6145a317d9b0890a172f37bbfea80d208f96e8b3cb9d6b95f0b975c", "1.1.0243 VCHAT11.EXE"},
    {"6112038cc0d4752016ed9e13c7e40f0fd4c5fef974d759bab38b9aaa6acdbc0c", "1.1.0243 CHATSOCK.DLL"},
    {"e7035c2c1096deeecf87ffb83b7dcee89528b28cc31a2439e3d6bae0c403d68e", "Avatar Wizard 2.0.0.108 AvaWiz2.exe"},
    {"8210600056eb5d20a53fa4ac9bfa5039e118d029625deed61d1fba108f805169", "Author 1.1.0005 author11.exe"},
};

const char* lookup_known_hash(const std::string& sha) {
    for (const auto& kh : kKnownHashes) {
        if (sha == kh.sha256) return kh.label;
    }
    return nullptr;
}

std::string env_str(const char* name) {
    const char* v = std::getenv(name);
    return (v && *v) ? std::string(v) : std::string();
}

std::string home_dir() {
#ifdef _WIN32
    std::string p = env_str("USERPROFILE");
    if (!p.empty()) return p;
    return env_str("HOMEDRIVE") + env_str("HOMEPATH");
#else
    return env_str("HOME");
#endif
}

bool looks_like_vchat_dir(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (ec) break;
        const std::string low = vchat::ascii_lower(e.path().filename().string());
        if ((low == "worlds" || low == "newworlds" || low == "shared" || low == "binaries") &&
            e.is_directory(ec)) {
            return true;
        }
        if (low == "vchat20.exe" && e.is_regular_file(ec)) {
            return true;
        }
    }
    return !vchat::worldfolder::find_worlds(dir.string(), 1).empty();
}

// Pure C++17 SHA-256 (FIPS 180-4)
struct Sha256Ctx {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    uint64_t bitlen = 0;
    uint8_t buf[64]{};
    size_t buflen = 0;

    static inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32u - n)); }

    void transform(const uint8_t block[64]) {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(block[i * 4]) << 24) | (uint32_t(block[i * 4 + 1]) << 16) |
                   (uint32_t(block[i * 4 + 2]) << 8) | uint32_t(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ ((~e) & g);
            const uint32_t t1 = h + S1 + ch + k[i] + w[i];
            const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        state[0] += a; state[1] += b; state[2] += c; state[3] += d;
        state[4] += e; state[5] += f; state[6] += g; state[7] += h;
    }

    void update(const uint8_t* data, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            buf[buflen++] = data[i];
            if (buflen == 64) {
                transform(buf);
                bitlen += 512;
                buflen = 0;
            }
        }
    }

    std::string final_hex() {
        bitlen += uint64_t(buflen) * 8u;
        buf[buflen++] = 0x80;
        if (buflen > 56) {
            while (buflen < 64) buf[buflen++] = 0;
            transform(buf);
            buflen = 0;
        }
        while (buflen < 56) buf[buflen++] = 0;
        for (int i = 7; i >= 0; --i) {
            buf[buflen++] = static_cast<uint8_t>((bitlen >> (i * 8)) & 0xFFu);
        }
        transform(buf);
        static const char hex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (int i = 0; i < 8; ++i) {
            for (int j = 0; j < 8; ++j) {
                out[size_t(i * 8 + j)] = hex[(state[i] >> ((7 - j) * 4)) & 0xFu];
            }
        }
        return out;
    }
};

#ifndef __EMSCRIPTEN__

#ifdef _WIN32
// CreateProcess would look in the current folder too, which may be one full of downloads.
std::string find_program(const std::string& name) {
    if (name.find_first_of("/\\:") != std::string::npos) return name;
    std::istringstream dirs(env_str("PATH"));
    for (std::string dir; std::getline(dirs, dir, ';');) {
        dir.erase(std::remove(dir.begin(), dir.end(), '"'), dir.end());
        const fs::path p = fs::path(dir) / name;
        const DWORD kind = p.is_absolute() ? GetFileAttributesA(p.string().c_str()) : INVALID_FILE_ATTRIBUTES;
        if (kind != INVALID_FILE_ATTRIBUTES && !(kind & FILE_ATTRIBUTE_DIRECTORY)) return p.string();
    }
    return {};
}
#endif

int run_process_silent(std::vector<std::string> args) {
    if (args.empty()) return -1;
#ifdef _WIN32
    args[0] = find_program(args[0]);
    if (args[0].empty()) return -1;
    auto quote_win = [](const std::string& a) -> std::string {
        if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
        std::string out = "\"";
        for (size_t i = 0; i < a.size(); ++i) {
            size_t bs = 0;
            while (i < a.size() && a[i] == '\\') { ++bs; ++i; }
            if (i == a.size()) {
                out.append(bs * 2, '\\');
                break;
            }
            if (a[i] == '"') {
                out.append(bs * 2 + 1, '\\');
                out.push_back('"');
            } else {
                out.append(bs, '\\');
                out.push_back(a[i]);
            }
        }
        out.push_back('"');
        return out;
    };
    std::string cmdline;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i > 0) cmdline.push_back(' ');
        cmdline += quote_win(args[i]);
    }
    std::vector<char> mutable_cmd(cmdline.begin(), cmdline.end());
    mutable_cmd.push_back('\0');
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return -1;
    }
    WaitForSingleObject(pi.hProcess, 180000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
#else
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        std::vector<char*> cargs;
        cargs.reserve(args.size() + 1);
        for (const auto& s : args) cargs.push_back(const_cast<char*>(s.c_str()));
        cargs.push_back(nullptr);
        if (FILE* f = freopen("/dev/null", "w", stdout)) { (void)f; }
        if (FILE* f = freopen("/dev/null", "w", stderr)) { (void)f; }
        execvp(cargs[0], cargs.data());
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
#endif
}

// Beside the program, as in the packages, or in the checkout that the program was built in. Nowhere
// else, because what is found here is run.
std::string find_setup_helper_script() {
    const char* base = SDL_GetBasePath();
    if (!base) return {};
    std::error_code ec;
    fs::path dir(base);
    if (dir.filename().empty()) dir = dir.parent_path();
    for (int up = 0; up < 5; ++up, dir = dir.parent_path()) {
        const fs::path script = dir / "tools" / "vchat_setup_gui.py";
        const bool ours = up == 0 || fs::is_regular_file(dir / "client" / "src" / "originals_setup.cpp", ec);
        if (ours && fs::is_regular_file(script, ec)) return script.string();
    }
    return {};
}

int64_t find_mscf_offset(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return -1;
    static const char sig[8] = {'M', 'S', 'C', 'F', '\0', '\0', '\0', '\0'};
    std::vector<char> buf(65536);
    std::string tail;
    int64_t base = 0;
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const auto got = static_cast<size_t>(in.gcount());
        if (got == 0) break;
        std::string chunk = tail;
        chunk.append(buf.data(), got);
        const size_t pos = chunk.find(std::string(sig, 8));
        if (pos != std::string::npos) {
            return base - static_cast<int64_t>(tail.size()) + static_cast<int64_t>(pos);
        }
        base += static_cast<int64_t>(got);
        tail = (chunk.size() >= 7) ? chunk.substr(chunk.size() - 7) : chunk;
    }
    return -1;
}

bool is_inno_setup_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::string head(1024 * 1024, '\0');
    in.read(head.data(), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<size_t>(in.gcount()));
    return head.find("Inno Setup Setup Data") != std::string::npos ||
           head.find("Inno Setup Messages") != std::string::npos;
}

void copy_tree_merge(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    fs::create_directories(dst, ec);
    for (const auto& entry : fs::recursive_directory_iterator(src, ec)) {
        if (ec) break;
        const fs::path rel = fs::relative(entry.path(), src, ec);
        if (ec) continue;
        const fs::path target = dst / rel;
        if (entry.is_directory(ec)) {
            fs::create_directories(target, ec);
        } else if (entry.is_regular_file(ec)) {
            fs::create_directories(target.parent_path(), ec);
            fs::copy_file(entry.path(), target, fs::copy_options::overwrite_existing, ec);
        }
    }
}

void collect_core_binaries(const fs::path& search_root, const fs::path& binaries_dir) {
    std::error_code ec;
    std::map<std::string, std::string> core_map;
    for (const char* m : kCoreBinaries) core_map[vchat::ascii_lower(m)] = m;
    for (const auto& entry : fs::recursive_directory_iterator(search_root, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string low = vchat::ascii_lower(entry.path().filename().string());
        auto it = core_map.find(low);
        if (it == core_map.end()) continue;
        fs::create_directories(binaries_dir, ec);
        const fs::path dst = binaries_dir / it->second;
        if (!fs::is_regular_file(dst, ec)) {
            fs::copy_file(entry.path(), dst, fs::copy_options::overwrite_existing, ec);
        }
    }
}

bool extract_cab_native(const fs::path& src, const fs::path& out_dir) {
    std::error_code ec;
    fs::create_directories(out_dir, ec);
#ifdef _WIN32
    const int64_t off = find_mscf_offset(src);
    if (off < 0) return false;
    const fs::path tmp_cab = out_dir / "_openvchat_tmp.cab";
    {
        std::ifstream fin(src, std::ios::binary);
        std::ofstream fout(tmp_cab, std::ios::binary | std::ios::trunc);
        if (!fin || !fout) return false;
        fin.seekg(off);
        fout << fin.rdbuf();
    }
    std::string expand_exe = "expand.exe";
    if (const std::string wd = env_str("WINDIR"); !wd.empty()) {
        fs::path cand = fs::path(wd) / "System32" / "expand.exe";
        if (fs::is_regular_file(cand, ec)) expand_exe = cand.string();
    }
    const int rc = run_process_silent({expand_exe, tmp_cab.string(), "-F:*", out_dir.string()});
    fs::remove(tmp_cab, ec);
    return rc == 0;
#else
    if (run_process_silent({"cabextract", "-q", "-d", out_dir.string(), src.string()}) == 0) {
        return true;
    }
    return run_process_silent({"7z", "x", "-y", "-o" + out_dir.string(), src.string()}) == 0;
#endif
}

void organize_cab_unpacked(const fs::path& work, const fs::path& dest_dir, const fs::path& binaries_dir) {
    std::error_code ec;
    collect_core_binaries(work, binaries_dir);
    for (const auto& entry : fs::directory_iterator(work, ec)) {
        if (ec || !entry.is_regular_file(ec)) continue;
        const std::string name = entry.path().filename().string();
        const std::string low = vchat::ascii_lower(name);
        if (low.size() > 4 && (low.compare(low.size() - 4, 4, ".png") == 0 ||
                               low.compare(low.size() - 4, 4, ".vwp") == 0)) {
            fs::path av = dest_dir / "Shared" / "Avatars";
            fs::create_directories(av, ec);
            fs::copy_file(entry.path(), av / name, fs::copy_options::overwrite_existing, ec);
        } else if (low == "lobby.exe" || low == "home.exe") {
            const std::string wname = (low == "home.exe") ? "Homespace" : "Lobby";
            const fs::path sub = work / ("_sub_" + wname);
            if (extract_cab_native(entry.path(), sub)) {
                const fs::path wdir = dest_dir / "Worlds" / wname;
                for (const auto& f : fs::recursive_directory_iterator(sub, ec)) {
                    if (ec || !f.is_regular_file(ec)) continue;
                    const std::string fn = f.path().filename().string();
                    const std::string flow = vchat::ascii_lower(fn);
                    fs::path target_dir;
                    if (flow == "world.wdb" || flow == "world.pal" || flow == "hotlinks.txt" ||
                        flow == "about.txt" || flow == "world.adf") {
                        target_dir = wdir / "Data";
                    } else if (flow.size() > 4 && flow.compare(flow.size() - 4, 4, ".gif") == 0) {
                        target_dir = wdir / "Images";
                    } else if (flow == "sound.htm" ||
                               (flow.size() > 4 && (flow.compare(flow.size() - 4, 4, ".wav") == 0 ||
                                                    flow.compare(flow.size() - 4, 4, ".mid") == 0))) {
                        target_dir = wdir / "Sounds";
                    } else if (flow.size() > 4 && (flow.compare(flow.size() - 4, 4, ".png") == 0 ||
                                                   flow.compare(flow.size() - 4, 4, ".vwp") == 0)) {
                        target_dir = wdir / "Avatars";
                    }
                    if (!target_dir.empty()) {
                        fs::create_directories(target_dir, ec);
                        fs::copy_file(f.path(), target_dir / fn, fs::copy_options::overwrite_existing, ec);
                    }
                }
            }
        }
    }
}

#endif // !__EMSCRIPTEN__

} // namespace

std::string default_config_path() {
    if (const std::string ov = env_str("OPENVCHAT_CONFIG"); !ov.empty()) {
        return ov;
    }
#ifdef _WIN32
    std::string base = env_str("LOCALAPPDATA");
    if (base.empty()) {
        const std::string h = home_dir();
        if (!h.empty()) base = (fs::path(h) / "AppData" / "Local").string();
    }
    if (!base.empty()) {
        return (fs::path(base) / "OpenVChat" / "openvchat.ini").string();
    }
    return "openvchat.ini";
#elif defined(__APPLE__)
    const std::string h = home_dir();
    if (!h.empty()) {
        return (fs::path(h) / "Library" / "Application Support" / "OpenVChat" / "openvchat.ini").string();
    }
    return "openvchat.ini";
#else
    std::string xdg = env_str("XDG_CONFIG_HOME");
    if (xdg.empty()) {
        const std::string h = home_dir();
        if (!h.empty()) xdg = (fs::path(h) / ".config").string();
    }
    if (!xdg.empty()) {
        return (fs::path(xdg) / "openvchat" / "openvchat.ini").string();
    }
    return "openvchat.ini";
#endif
}

std::string default_vchat_files_dir() {
#ifdef _WIN32
    std::string base = env_str("LOCALAPPDATA");
    if (base.empty()) {
        const std::string h = home_dir();
        if (!h.empty()) base = (fs::path(h) / "AppData" / "Local").string();
    }
    if (!base.empty()) {
        return (fs::path(base) / "OpenVChat" / "vchat-files").string();
    }
    return "vchat-files";
#elif defined(__APPLE__)
    const std::string h = home_dir();
    if (!h.empty()) {
        return (fs::path(h) / "Library" / "Application Support" / "OpenVChat" / "vchat-files").string();
    }
    return "vchat-files";
#else
    std::string xdg = env_str("XDG_DATA_HOME");
    if (xdg.empty()) {
        const std::string h = home_dir();
        if (!h.empty()) xdg = (fs::path(h) / ".local" / "share").string();
    }
    if (!xdg.empty()) {
        return (fs::path(xdg) / "openvchat" / "vchat-files").string();
    }
    return "vchat-files";
#endif
}

std::string sha256_hex(const uint8_t* data, size_t len) {
    Sha256Ctx ctx;
    if (data && len > 0) ctx.update(data, len);
    return ctx.final_hex();
}

std::string sha256_file_hex(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    Sha256Ctx ctx;
    uint8_t buf[65536];
    while (in) {
        in.read(reinterpret_cast<char*>(buf), sizeof(buf));
        const auto got = static_cast<size_t>(in.gcount());
        if (got > 0) ctx.update(buf, got);
    }
    return ctx.final_hex();
}

std::vector<std::string> detect_vchat_installs() {
    std::vector<fs::path> candidates;
    candidates.push_back(fs::path(default_vchat_files_dir()));

#ifdef _WIN32
    auto query_reg = [&](HKEY hive, const char* subkey) {
        for (const char* val : {"Path", ""}) {
            char buf[1024]{};
            DWORD sz = sizeof(buf);
            if (RegGetValueA(hive, subkey, val, RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS && buf[0] != '\0') {
                fs::path p(buf);
                std::error_code ec;
                if (fs::is_regular_file(p, ec)) p = p.parent_path();
                candidates.push_back(p);
            }
        }
    };
    query_reg(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\vchat20.exe");
    query_reg(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\App Paths\\vchat20.exe");
    query_reg(HKEY_CURRENT_USER, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\vchat20.exe");

    const std::string pf86 = env_str("ProgramFiles(x86)").empty() ? "C:\\Program Files (x86)" : env_str("ProgramFiles(x86)");
    const std::string pf = env_str("ProgramFiles").empty() ? "C:\\Program Files" : env_str("ProgramFiles");
    for (const std::string& base : {pf86, pf}) {
        candidates.push_back(fs::path(base) / "Microsoft V-Chat 2.0");
        candidates.push_back(fs::path(base) / "Microsoft V-Chat");
        candidates.push_back(fs::path(base) / "Microsoft V-Chat" / "V-Chat");
    }
#elif !defined(__EMSCRIPTEN__)
    const std::string h = home_dir();
    if (!h.empty()) {
        candidates.push_back(fs::path(h) / ".wine/drive_c/Program Files (x86)/Microsoft V-Chat 2.0");
        candidates.push_back(fs::path(h) / ".wine/drive_c/Program Files/Microsoft V-Chat 2.0");
        candidates.push_back(fs::path(h) / ".wine/drive_c/Program Files (x86)/Microsoft V-Chat");
    }
#endif

    std::vector<std::string> out;
    std::set<std::string> seen;
    std::error_code ec;
    for (const auto& c : candidates) {
        if (c.empty() || !fs::is_directory(c, ec)) continue;
        fs::path norm = fs::weakly_canonical(c, ec);
        if (ec) norm = c;
        const std::string key = vchat::ascii_lower(norm.string());
        if (seen.count(key)) continue;
        if (looks_like_vchat_dir(norm)) {
            seen.insert(key);
            out.push_back(norm.string());
        }
    }
    return out;
}

AssetInventory scan_vchat_assets(const std::string& vchat_root,
                                 const std::string& binaries_dir) {
    AssetInventory inv;
    inv.root = vchat_root;
    inv.binaries_dir = binaries_dir;

    std::error_code ec;
    std::map<std::string, std::string> found_bins;
    std::set<std::string> core_low;
    for (const char* m : kCoreBinaries) core_low.insert(vchat::ascii_lower(m));

    if (!vchat_root.empty() && fs::is_directory(vchat_root, ec)) {
        inv.world_count = static_cast<int>(vchat::worldfolder::find_worlds(vchat_root).size());
        std::set<std::string> avatars;
        for (const auto& entry : fs::recursive_directory_iterator(vchat_root, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const std::string low = vchat::ascii_lower(entry.path().filename().string());
            if (core_low.count(low) && !found_bins.count(low)) {
                found_bins[low] = entry.path().string();
            }
            if (low.size() > 4 && low.compare(low.size() - 4, 4, ".gif") == 0) {
                inv.texture_count++;
            } else if (low.size() > 4 && low.compare(low.size() - 4, 4, ".wav") == 0) {
                inv.sound_count++;
            } else if (low.size() > 4 && low.compare(low.size() - 4, 4, ".vwp") == 0) {
                avatars.insert(vchat::ascii_lower(entry.path().string()));
            } else if (low.size() > 4 && low.compare(low.size() - 4, 4, ".png") == 0) {
                const std::string pl = vchat::ascii_lower(entry.path().parent_path().string());
                if (pl.find("avatar") != std::string::npos || pl.find("cache") != std::string::npos) {
                    avatars.insert(vchat::ascii_lower(entry.path().string()));
                }
            }
        }
        inv.avatar_count = static_cast<int>(avatars.size());
    }

    if (!binaries_dir.empty() && fs::is_directory(binaries_dir, ec)) {
        for (const auto& entry : fs::recursive_directory_iterator(binaries_dir, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            const std::string low = vchat::ascii_lower(entry.path().filename().string());
            if (core_low.count(low)) {
                found_bins[low] = entry.path().string();
            }
        }
    }

#ifdef _WIN32
    const std::string wd = env_str("WINDIR").empty() ? "C:\\Windows" : env_str("WINDIR");
    for (const char* sub : {"SysWOW64", "System32"}) {
        fs::path sysd = fs::path(wd) / sub;
        if (!fs::is_directory(sysd, ec)) continue;
        for (const char* dll : kSystemInstallDlls) {
            const std::string low = vchat::ascii_lower(dll);
            if (!found_bins.count(low)) {
                fs::path cand = sysd / dll;
                if (fs::is_regular_file(cand, ec)) {
                    found_bins[low] = cand.string();
                }
            }
        }
    }
#endif

    for (const char* mod : kCoreBinaries) {
        BinaryVerifyEntry e;
        e.name = mod;
        auto it = found_bins.find(vchat::ascii_lower(mod));
        if (it == found_bins.end()) {
            e.status = "missing";
        } else {
            e.path = it->second;
            e.sha256 = sha256_file_hex(e.path);
            if (const char* lbl = lookup_known_hash(e.sha256)) {
                e.status = "verified";
                e.verified_label = lbl;
                inv.verified_binaries++;
            } else {
                e.status = "unknown";
            }
        }
        inv.binaries.push_back(std::move(e));
    }
    return inv;
}

AssetImportOutcome import_vchat_source(const std::string& source_path,
                                       const std::string& dest_dir_in) {
    AssetImportOutcome out;
#ifdef __EMSCRIPTEN__
    (void)source_path;
    (void)dest_dir_in;
    out.message = "Archive import is available on desktop builds; drag-and-drop world folders in the web build.";
    return out;
#else
    std::error_code ec;
    const fs::path src(source_path);
    if (!fs::exists(src, ec)) {
        out.message = "Selected path does not exist: " + source_path;
        return out;
    }
    const fs::path dest = dest_dir_in.empty() ? fs::path(default_vchat_files_dir()) : fs::path(dest_dir_in);
    const fs::path bins_dir = dest / "Binaries";

    // Case 1: Existing directory (installed V-Chat or extracted folder)
    if (fs::is_directory(src, ec)) {
        out.vchat_root = src.string();
        fs::path chosen_bins = (fs::is_directory(src / "Binaries", ec)) ? (src / "Binaries") : src;
#ifdef _WIN32
        // Mirror core binaries + SysWOW64 DLLs to user-writable Binaries folder so associated tools find all 8.
        collect_core_binaries(src, bins_dir);
        const std::string wd = env_str("WINDIR").empty() ? "C:\\Windows" : env_str("WINDIR");
        for (const char* sub : {"SysWOW64", "System32"}) {
            fs::path sysd = fs::path(wd) / sub;
            for (const char* dll : kSystemInstallDlls) {
                fs::path cand = sysd / dll;
                if (fs::is_regular_file(cand, ec) && !fs::is_regular_file(bins_dir / dll, ec)) {
                    fs::create_directories(bins_dir, ec);
                    fs::copy_file(cand, bins_dir / dll, fs::copy_options::overwrite_existing, ec);
                }
            }
        }
        if (fs::is_directory(bins_dir, ec) && !fs::is_empty(bins_dir, ec)) {
            chosen_bins = bins_dir;
        }
#endif
        out.binaries_dir = chosen_bins.string();
        out.inventory = scan_vchat_assets(out.vchat_root, out.binaries_dir);
        out.ok = (out.inventory.world_count > 0 || out.inventory.verified_binaries > 0 || out.inventory.avatar_count > 0);
        out.message = out.ok
            ? ("Linked V-Chat folder (" + std::to_string(out.inventory.world_count) + " worlds, " +
               std::to_string(out.inventory.avatar_count) + " avatars, " +
               std::to_string(out.inventory.verified_binaries) + "/8 verified binaries).")
            : "No V-Chat worlds, avatars, or binaries found in the selected folder.";
        return out;
    }

    // Case 2: Archive or installer (.zip, .exe, .cab)
    // Prefer bundled tools/vchat_setup_gui.py when Python is installed (handles every archive type uniformly).
    const std::string helper = find_setup_helper_script();
    if (!helper.empty()) {
        for (const char* py : {
#ifdef _WIN32
                 "python.exe", "py.exe"
#else
                 "python3", "python"
#endif
             }) {
            std::vector<std::string> cmd = {py, helper, "--import", src.string(), "--dest", dest.string(), "--no-save"};
            const int rc = run_process_silent(cmd);
            if (rc == 0) {
                out.vchat_root = dest.string();
                out.binaries_dir = bins_dir.string();
                out.inventory = scan_vchat_assets(out.vchat_root, out.binaries_dir);
                out.ok = true;
                out.message = "Imported archive into " + out.vchat_root + " (" +
                              std::to_string(out.inventory.world_count) + " worlds, " +
                              std::to_string(out.inventory.avatar_count) + " avatars, " +
                              std::to_string(out.inventory.verified_binaries) + "/8 verified binaries).";
                return out;
            }
            // If helper preserved an Inno Setup .exe inside dest because innoextract wasn't installed, offer launch
            if (fs::is_directory(dest, ec)) {
                for (const auto& e : fs::directory_iterator(dest, ec)) {
                    if (e.is_regular_file(ec) && vchat::ascii_lower(e.path().extension().string()) == ".exe" &&
                        is_inno_setup_file(e.path())) {
                        out.needs_inno_launcher = true;
                        out.installer_to_launch = e.path().string();
                        out.message = "Inno Setup installer extracted to " + e.path().filename().string() +
                                      ". Click 'Run Installer Normally', finish setup, then click 'Auto-Detect Installed V-Chat'.";
                        return out;
                    }
                }
            }
        }
    }

    // Native C++ fallback (no Python needed!)
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path work = fs::temp_directory_path(ec) / ("openvchat_imp_" + std::to_string(stamp));
    fs::create_directories(work, ec);
    fs::create_directories(dest, ec);

    const std::string ext = vchat::ascii_lower(src.extension().string());
    bool extracted = false;
    if (ext == ".zip") {
#ifdef _WIN32
        std::string tar_exe = "tar.exe";
        if (const std::string wd = env_str("WINDIR"); !wd.empty()) {
            fs::path cand = fs::path(wd) / "System32" / "tar.exe";
            if (fs::is_regular_file(cand, ec)) tar_exe = cand.string();
        }
        extracted = (run_process_silent({tar_exe, "-xf", src.string(), "-C", work.string()}) == 0);
#else
        extracted = (run_process_silent({"unzip", "-qq", "-o", src.string(), "-d", work.string()}) == 0);
#endif
        if (extracted) {
            // Check for Inno Setup exe inside the zip (e.g. Museum Suite Setup.zip)
            for (const auto& e : fs::recursive_directory_iterator(work, ec)) {
                if (ec || !e.is_regular_file(ec)) continue;
                if (vchat::ascii_lower(e.path().extension().string()) == ".exe" && is_inno_setup_file(e.path())) {
                    if (run_process_silent({"innoextract", "-s", "-d", (work / "_inno").string(), e.path().string()}) == 0) {
                        const fs::path app = work / "_inno" / "app";
                        if (fs::is_directory(app, ec)) {
                            for (const char* sub : {"Worlds", "NewWorlds", "Shared", "Cache"}) {
                                if (auto s = vchat::worldfolder::find_child_ci(app.string(), sub)) {
                                    copy_tree_merge(fs::path(*s), dest / sub);
                                }
                            }
                        }
                        collect_core_binaries(work / "_inno", bins_dir);
                    } else {
                        const fs::path preserved = dest / e.path().filename();
                        fs::copy_file(e.path(), preserved, fs::copy_options::overwrite_existing, ec);
                        fs::remove_all(work, ec);
                        out.needs_inno_launcher = true;
                        out.installer_to_launch = preserved.string();
                        out.message = "This zip contains an Inno Setup installer (" + preserved.filename().string() +
                                      "). Click 'Run Installer Normally', finish setup, then click 'Auto-Detect Installed V-Chat'.";
                        return out;
                    }
                }
            }
            for (const auto& wf : vchat::worldfolder::find_worlds(work.string())) {
                fs::path wpath(wf);
                copy_tree_merge(wpath, dest / "Worlds" / wpath.filename());
            }
            collect_core_binaries(work, bins_dir);
        }
    } else if (find_mscf_offset(src) >= 0) {
        extracted = extract_cab_native(src, work);
        if (extracted) {
            organize_cab_unpacked(work, dest, bins_dir);
        }
    } else if (is_inno_setup_file(src)) {
        if (run_process_silent({"innoextract", "-s", "-d", work.string(), src.string()}) == 0) {
            extracted = true;
            const fs::path app = work / "app";
            if (fs::is_directory(app, ec)) {
                for (const char* sub : {"Worlds", "NewWorlds", "Shared", "Cache"}) {
                    if (auto s = vchat::worldfolder::find_child_ci(app.string(), sub)) {
                        copy_tree_merge(fs::path(*s), dest / sub);
                    }
                }
            }
            collect_core_binaries(work, bins_dir);
        } else {
            fs::remove_all(work, ec);
            out.needs_inno_launcher = true;
            out.installer_to_launch = src.string();
            out.message = "Inno Setup installer detected and 'innoextract' is not installed. "
                          "Click 'Run Installer Normally', finish setup, then click 'Auto-Detect Installed V-Chat'.";
            return out;
        }
    }

    fs::remove_all(work, ec);
    if (!extracted) {
        out.message = "Could not extract '" + src.filename().string() + "'. Supported formats: V-Chat folder, .zip, .cab, or V-Chat .exe installer.";
        return out;
    }

    out.vchat_root = dest.string();
    out.binaries_dir = bins_dir.string();
    out.inventory = scan_vchat_assets(out.vchat_root, out.binaries_dir);
    out.ok = (out.inventory.world_count > 0 || out.inventory.verified_binaries > 0 || out.inventory.avatar_count > 0);
    out.message = out.ok
        ? ("Imported into " + out.vchat_root + " (" + std::to_string(out.inventory.world_count) + " worlds, " +
           std::to_string(out.inventory.avatar_count) + " avatars, " +
           std::to_string(out.inventory.verified_binaries) + "/8 verified binaries).")
        : "Archive extracted, but no V-Chat worlds, avatars, or binaries were recognized.";
    return out;
#endif
}

} // namespace openvchat
