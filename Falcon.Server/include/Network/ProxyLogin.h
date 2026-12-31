#pragma once

#include <string>
#include <vector>

class NetworkIdentifier;
class PluginServices;

// what a proxy says of a player: it checks the Xbox account itself and signs a new login with its own key, only the
// address it connects from tells it apart
struct ProxyLogin {
    // every proxy writes them its own way: the plugin that provides this service reads them. Request: the XUID of the
    // login token or an empty line, then the client data as JSON. Answer: the address of the player, then on the next
    // line the XUID, left out when the proxy checked no account
    static constexpr const char *READER_SERVICE = "falcon:proxy-login";

    // canonical, empty when no plugin could read one
    std::string mAddress;
    // empty when the proxy checked no account
    std::string mXuid;

    static ProxyLogin read(const std::string &clientData, const std::string &tokenXuid, PluginServices &services);

    static bool isTrusted(const std::vector<std::string> &proxies, const NetworkIdentifier &id);
};
