#pragma once

#include "World/Level/Block/PlantBlock.h"

// spreads to the places around it, and grows into a huge mushroom
class MushroomBlock : public PlantBlock {
public:
    using PlantBlock::PlantBlock;

    static bool matches(const std::string &identifier);

    bool onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                        ServerPlayer *player, bool rapid) const override;

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

private:
    bool _canSpreadTo(Level &level, const Vector3i &position) const;
};
