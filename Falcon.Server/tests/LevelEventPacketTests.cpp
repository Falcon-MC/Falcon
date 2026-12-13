#include "Core/Utility/BinaryStream.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/BlockNetworkIdMap.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"

#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the data a client of another version reads from the event
    int32_t sentData(const PacketCodecContext &context, int32_t eventId, int32_t data) {
        LevelEventPacket packet;
        packet.mEventId = eventId;
        packet.mData = data;
        BinaryStream stream;
        packet.write(stream, context);
        ReadOnlyBinaryStream input(stream.getBuffer());
        input.getVarInt();
        input.getVector3f();
        return input.getVarInt();
    }
}

int main() {
    try {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);
        auto map = std::make_shared<BlockNetworkIdMap>();
        map->add(1234, 5678);
        context.setBlockNetworkIds(map);

        require(sentData(context, LevelEventPacket::ParticleDestroy, 1234) == 5678,
                "the destroy particles kept the server's block");
        require(sentData(context, LevelEventPacket::ParticleDestroyNoSound, 1234) == 5678,
                "the destroy particles without sound kept the server's block");
        require(sentData(context, LevelEventPacket::ParticleSplash, 1234) == 1234,
                "an event without a block had its data translated");
        std::cout << "level event packet checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
