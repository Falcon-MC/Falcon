#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class Level;

class DaylightDetectorBlock : public Block {
public:
    explicit DaylightDetectorBlock(const Block &base);

    static bool matches(const std::string &identifier);

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    const char *getBlockActorId() const override;

    bool isSignalSource() const override;

    // the sky light it stands in, the lower the further the sun is from noon; what is missing of it when inverted
    static int computeSignal(Level &level, const Vector3i &position, bool inverted);

    // shows the signal of the light on the block when it changed: the circuit reads it there
    static void readLight(Level &level, const Vector3i &position, const BlockState &state);
};
