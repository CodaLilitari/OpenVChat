// OpenVChat SDL3 Client — Shared V-Chat 2.0 config paths, auto-detection, SHA-256 verification, and archive import.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace openvchat {

struct BinaryVerifyEntry {
    std::string name;
    std::string status;         // "verified", "unknown", or "missing"
    std::string verified_label; // e.g. "2.0.0.220 vchat20.exe"
    std::string path;
    std::string sha256;
};

struct AssetInventory {
    std::string root;
    std::string binaries_dir;
    int world_count = 0;
    int avatar_count = 0;
    int texture_count = 0;
    int sound_count = 0;
    int verified_binaries = 0;
    std::vector<BinaryVerifyEntry> binaries;
};

struct AssetImportOutcome {
    bool ok = false;
    bool needs_inno_launcher = false;
    std::string installer_to_launch;
    std::string vchat_root;
    std::string binaries_dir;
    std::string message;
    AssetInventory inventory;
};

// Shared user config path (identical across openvchat-client, vchatfmt, MCP, and Blender add-on).
std::string default_config_path();

// Default user-writable folder for extracted V-Chat 2.0 worlds, avatars, art, and binaries.
std::string default_vchat_files_dir();

// Pure C++17 SHA-256 digest of raw bytes / file (lowercase 64-hex string).
std::string sha256_hex(const uint8_t* data, size_t len);
std::string sha256_file_hex(const std::string& path);

// Auto-detect existing Microsoft V-Chat 2.0 installations or previously extracted OpenVChat asset folders.
std::vector<std::string> detect_vchat_installs();

// Scan a V-Chat root (and optional binaries dir + Windows SysWOW64 DLLs) and verify SHA-256 hashes.
AssetInventory scan_vchat_assets(const std::string& vchat_root,
                                 const std::string& binaries_dir = "");

// Import V-Chat worlds, avatars, art, and verified binaries from a folder, .zip, .exe, or .cab.
// Never modifies or deletes source_path.
AssetImportOutcome import_vchat_source(const std::string& source_path,
                                       const std::string& dest_dir = "");

} // namespace openvchat
