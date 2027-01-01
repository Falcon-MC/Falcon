#pragma once

#include "World/Level/Block/Block.h"

class SpeleothemBlock : public Block {
public:
    explicit SpeleothemBlock(const Block &block) : Block(block) {}

    // one hanging from nothing falls, one standing on nothing breaks: neither checks itself when it is placed
    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    // one that lost its hold goes a tick later, if nothing holds it by then
    void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                           const BlockState &state) const override;

    // what changes beside it says nothing of its hold
    bool watchesNeighbour(const Vector3i &position, const BlockState &state, const Vector3i *changed) const override {
        (void) state;
        return changed == nullptr || (changed->x == position.x && changed->z == position.z);
    }

protected:
    bool isHeld(Level &level, const Vector3i &position, const BlockState &state) const;

    static bool isHanging(const BlockState &state);

    bool pointsTowards(const BlockState &state, bool hanging) const;

    static constexpr int32_t MAX_TIP_SEARCH = 7;

    bool findTip(Level &level, const Vector3i &root, bool hanging, Vector3i &tip,
                 int32_t maxSearch = MAX_TIP_SEARCH) const;

    bool canTipGrow(Level &level, const Vector3i &tip, bool hanging) const;

    void grow(Level &level, const Vector3i &tip, bool hanging) const;

    void refreshThickness(Level &level, const Vector3i &position, bool hanging) const;
};
