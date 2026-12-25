#include "Core/Utility/BinaryDataException.h"
#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Network/PacketRateLimiter.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/PacketCodecContext.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "Protocol/Packets/SubChunkRequestPacket.h"
#include "Protocol/Types/BlockDefinitionRegistry.h"
#include "Protocol/Types/ItemDefinitionRegistry.h"
#include "Protocol/Types/SerializedSkin.h"
#include "World/Level/Chunk/SubChunk.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    SkinImageData image(int32_t width, int32_t height) {
        SkinImageData data;
        data.mWidth = width;
        data.mHeight = height;
        data.mData.assign((size_t) width * (size_t) height * 4, (char) 0x7f);
        return data;
    }

    SerializedSkin plainSkin() {
        SerializedSkin skin;
        skin.mSkinId = "test.skin";
        skin.mFullSkinId = "test.skin";
        skin.mSkinData = image(64, 64);
        return skin;
    }

    bool decodes(uint32_t flags) {
        BlockDefinitionRegistry blocks;
        ItemDefinitionRegistry items;
        PacketCodecContext context(blocks, items);

        PlayerAuthInputPacket packet;
        packet.mInputData.assign(flags, 0);
        BinaryStream written;
        packet.write(written, context);

        ReadOnlyBinaryStream stream(written.getBuffer());
        PlayerAuthInputPacket read;
        try {
            read.read(stream, context);
        } catch (const BinaryDataException &) {
            return false;
        }
        return read.mInputData.size() == flags;
    }

    // every check on an input walks its flag list: a list no client sends is refused before it is built
    void inputFlagsAreBounded() {
        require(decodes(0) && decodes(PlayerAuthInputPacket::MAX_INPUT_FLAGS), "a usual input was refused");
        require(!decodes(PlayerAuthInputPacket::MAX_INPUT_FLAGS + 1), "an input with too many flags was read");
    }

    // a request holding many sub-chunks spends as many tokens as it asks for
    void rateLimitCountsWhatIsAsked() {
        PacketRateLimiter::Rates rates{};
        rates[(size_t) RateLimitedPacket::SubChunk] = (int) SubChunkRequestPacket::MAX_SUB_CHUNKS;
        rates[(size_t) RateLimitedPacket::Chat] = 2;
        PacketRateLimiter limiter(rates);
        require(limiter.tryAcquire(RateLimitedPacket::SubChunk, (double) SubChunkRequestPacket::MAX_SUB_CHUNKS),
                "a full request was refused with a full budget");
        require(!limiter.tryAcquire(RateLimitedPacket::SubChunk, (double) SubChunkRequestPacket::MAX_SUB_CHUNKS),
                "a second full request went through at once");
        require(limiter.tryAcquire(RateLimitedPacket::Chat) && limiter.tryAcquire(RateLimitedPacket::Chat)
                        && !limiter.tryAcquire(RateLimitedPacket::Chat),
                "a packet no longer costs one token");
    }

    void skinsAreBounded() {
        require(ServerNetworkHandler::isSkinWithinLimits(plainSkin()), "a plain skin was refused");

        SerializedSkin heavy = plainSkin();
        for (int index = 0; index < 9; ++index) {
            SkinAnimationData animation;
            animation.mImage = image(256, 256);
            heavy.mAnimations.push_back(animation);
        }
        require(!ServerNetworkHandler::isSkinWithinLimits(heavy), "a skin above the size limit was accepted");

        SerializedSkin crowded = plainSkin();
        crowded.mPersonaPieces.resize(1000);
        require(!ServerNetworkHandler::isSkinWithinLimits(crowded), "a skin with a thousand pieces was accepted");

        // a login keeps its player: what is over the limits goes, the rest stays
        ServerNetworkHandler::boundSkin(crowded);
        require(ServerNetworkHandler::isSkinWithinLimits(crowded)
                        && crowded.mSkinData.mData == plainSkin().mSkinData.mData,
                "bounding a skin did not keep its image");

        ServerNetworkHandler::boundSkin(heavy);
        require(ServerNetworkHandler::isSkinWithinLimits(heavy) && heavy.mAnimations.empty(),
                "bounding a heavy skin left it over the limit");

        SerializedSkin lying = plainSkin();
        lying.mSkinData.mWidth = 1;
        lying.mSkinData.mHeight = 1;
        ServerNetworkHandler::boundSkin(lying);
        require(lying.mSkinData.mWidth == 64 && lying.mSkinData.mHeight == 64
                        && lying.mSkinData.mData.size() == 64 * 64 * 4 && lying.mSkinId == "test.skin",
                "an image that lies about its size was kept");
    }
}

int main() {
    try {
        inputFlagsAreBounded();
        rateLimitCountsWhatIsAsked();
        skinsAreBounded();
        std::cout << "session hardening checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
