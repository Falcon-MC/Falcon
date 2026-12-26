#pragma once

#include <string>

class ServerNetworkHandler;

namespace PluginTransactions {
    inline constexpr const char *SERVICE = "falcon:transactions";

    std::string call(ServerNetworkHandler &owner, const std::string &plugin, const std::string &request);
}
