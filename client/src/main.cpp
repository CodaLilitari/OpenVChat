// OpenVChat 64-bit SDL3 Client — Entrypoint.
// Apache-2.0 with OpenVChat AI Attribution Addendum (see LICENSE and NOTICE).
#include "client_app.hpp"

#include <iostream>

int main(int argc, char** argv) {
    openvchat::ClientConfig cfg = openvchat::ClientConfig::from_args(argc, argv);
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
    std::cout << "\n";
    return app.run();
}
