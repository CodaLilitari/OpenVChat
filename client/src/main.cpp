// OpenVChat 64-bit SDL3 Client — Entrypoint.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "client_app.hpp"

#include <cstring>
#include <iostream>

namespace {

const char* const kHelp = R"(OpenVChat client: Microsoft V-Chat's worlds and chat, on today's computers.

Worlds:   --vchat-root FOLDER      your V-Chat files (Worlds, Shared, ...)
          --world NAME|FOLDER      open this world first
          --hd-pack FOLDER         32-bit PNG replacements for textures and avatars
Chat:     --server HOST            connect when it starts
          --port N  --tls          6667, or 6697 with TLS
          --tls-pin SHA256         accept exactly this certificate of --server
          --password WORD  --nick NAME  --channel #NAME  --avatar FILE
          --code-page N            the alphabet of people on the original V-Chat, if it is
                                   neither Western nor Cyrillic: 874 or 1250 to 1258
Picture:  --renderer classic|modern  --no-palette  --msaa 1|2|4  --width N  --height N
Sound:    --mute  --tts
Reading:  --high-contrast  --ui-scale N  --no-announce-gestures  --sr-transcript FILE
Agents:   --agent-port N           listen on 127.0.0.1:N (see docs/agents.md)
          --agent-token WORD       ask callers for it (better: OPENVCHAT_AGENT_TOKEN)
Testing:  --headless  --screenshot FILE  --frames N
Other:    --config FILE  --version  --help
)";

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            std::cout << kHelp;
            return 0;
        }
        if (!std::strcmp(argv[i], "--version")) {
            std::cout << "openvchat-client " OPENVCHAT_VERSION "\n";
            return 0;
        }
    }
    openvchat::ClientConfig cfg = openvchat::ClientConfig::from_args(argc, argv);
#ifdef __EMSCRIPTEN__
    static                      // the page calls for its frames after this function has returned
#endif
    openvchat::ClientApp app;
    std::string err;
    if (!app.init(cfg, &err)) {
        std::cerr << "OpenVChat client init failed: " << err << "\n";
        return 1;
    }
    std::cout << "OpenVChat client ready (" << app.renderer()->backend_name() << ")";
    if (app.scene().loaded()) {
        std::cout << " world=" << app.scene().name();
    }
    if (app.agent_bridge().running()) {
        std::cout << " agent_bridge=http://127.0.0.1:" << app.agent_bridge().bound_port();
    }
    std::cout << std::endl;
    return app.run();
}
