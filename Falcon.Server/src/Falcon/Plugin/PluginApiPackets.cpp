#include "World/Actor/Player/ServerPlayer.h"
#include "Network/ServerNetworkHandler.h"
#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPackets.h"
#include "Falcon/Plugin/PluginServerApi.h"

#include <string>

using namespace PluginApiHelpers;

namespace {
    int playerSendPacket(FalconPlayer *target, uint32_t packetId, const uint8_t *data, uint32_t length) {
        if (target == nullptr || packetId > 0x3ff || (data == nullptr && length != 0))
            return 0;

        ServerNetworkHandler &handler = owner();
        if (!handler.isTransportReady())
            return 0;

        const std::string payload = data == nullptr ? std::string()
                                                    : std::string(reinterpret_cast<const char *>(data), length);
        const NetworkIdentifier &id = player(target)->getNetworkIdentifier();
        std::string packet = PluginPackets::encode(packetId, payload);
        // the raw send skips the outbound filter: other plugins still see this packet go out
        if (!PluginPackets::onSend(PluginManager::getInstance(), id, packet))
            return 0;
        PluginPackets::followBlocks(handler, id, packet, true);
        handler.getNetworkHandler().send(id, packet);
        return 1;
    }
}

void PluginServerApi::fillPackets(FalconServerApi &api) {
    api.playerSendPacket = FALCON_API_GUARD(playerSendPacket);
}
