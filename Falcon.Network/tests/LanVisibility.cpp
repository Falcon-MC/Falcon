#include "Network/NetherNet/NetherNetInstance.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    class NoIpSupport : public RakPeerHelper::IPSupportInterface {
    public:
        void onReceiveIPSupport(RakPeerHelper::IPSupport support) override {
            (void) support;
        }
    };

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // whether a server hosted on this machine takes the port of the LAN discovery
    bool listensForLan(bool visible) {
        NoIpSupport ipSupport;
        NetherNetInstance server(ipSupport, true);
        server.setLanVisible(visible);
        ConnectionDefinition definition = ConnectionDefinition::createFromPorts(0, 0, 10);
        definition.mIPv4Address = "127.0.0.1";
        require(server.host(definition), "the server did not start");
        require(server.getBoundPort() != 0, "the server does not answer on its own port");
        const bool listens = server.isListeningForLan();
        server.disconnect();
        require(!server.isListeningForLan(), "a stopped server still listens for the LAN");
        return listens;
    }
}

int main() {
    const std::filesystem::path original = std::filesystem::current_path();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-lan-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        // the identity key is written where the server runs
        std::filesystem::create_directories(directory);
        std::filesystem::current_path(directory);
        require(listensForLan(true), "a server visible on the LAN does not listen for it");
        require(!listensForLan(false), "a server hidden from the LAN took the port of the other worlds");
        std::cout << "LAN visibility checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << "LAN visibility test failed: " << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::current_path(original, ignored);
    std::filesystem::remove_all(directory, ignored);
    return result;
}
