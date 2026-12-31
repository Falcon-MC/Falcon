#include "Network/ProxyLogin.h"

#include "Falcon/Plugin/PluginServices.h"
#include "Network/NetworkIdentifier.h"
#include "RakNet/RakNetTypes.h"

#include <algorithm>

namespace {
    const size_t MAX_XUID_LENGTH = 20;
    const std::string MAPPED_IPV4 = "::ffff:";

    bool isXuid(const std::string &xuid) {
        return !xuid.empty() && xuid.size() <= MAX_XUID_LENGTH && xuid.front() != '0'
               && xuid.find_first_not_of("0123456789") == std::string::npos;
    }

    // one text per address, or a ban misses the other ways to write it; empty when it is none
    std::string canonicalAddress(const std::string &text) {
        // a link-local address can carry the interface it was seen on
        const std::string bare = text.substr(0, text.find('%'));
        RakNet::SystemAddress address;
        if (bare.empty() || !address.FromString(bare.c_str(), 0))
            return std::string();

        const std::string canonical = address.ToString(false);
        const bool mapped = canonical.rfind(MAPPED_IPV4, 0) == 0 && canonical.find('.') != std::string::npos;
        return mapped ? canonical.substr(MAPPED_IPV4.size()) : canonical;
    }
}

ProxyLogin ProxyLogin::read(const std::string &clientData, const std::string &tokenXuid, PluginServices &services) {
    // a token text that is no XUID could hold a line break and pass for client data
    const std::string request = (isXuid(tokenXuid) ? tokenXuid : std::string()) + "\n" + clientData;
    const std::string answer = services.call(READER_SERVICE, request).value_or(std::string());

    const size_t line = answer.find('\n');
    const std::string xuid = line == std::string::npos ? std::string() : answer.substr(line + 1);
    return {canonicalAddress(answer.substr(0, line)), isXuid(xuid) ? xuid : std::string()};
}

bool ProxyLogin::isTrusted(const std::vector<std::string> &proxies, const NetworkIdentifier &id) {
    const std::string wanted = canonicalAddress(id.getObservedAddress());
    return !wanted.empty() && std::any_of(proxies.begin(), proxies.end(), [&wanted](const std::string &proxy) {
        return canonicalAddress(proxy) == wanted;
    });
}
