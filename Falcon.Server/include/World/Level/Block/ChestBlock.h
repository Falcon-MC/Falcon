#pragma once

#include "World/Level/Block/Block.h"

#include <string>

class ChestBlockActor;
class Level;

class ChestBlock : public Block {
public:
    // the game pairs a chest only with a chest of its kind; every copper chest is one kind, at any stage, waxed or not
    enum class Kind { Plain, Trapped, Copper };

    explicit ChestBlock(const Block &base);

    static bool matches(const std::string &identifier);

    virtual Kind getKind() const {
        return Kind::Plain;
    }

    const char *getBlockActorId() const override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    // the game pairs a chest whenever a block change makes its block actor: a player, /setblock or /fill alike
    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;

    // only while nobody has it open
    bool seatsPet(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool isJukeboxPlaylistSource() const override {
        return true;
    }

    static ChestBlockActor &getOrCreate(Level &level, const Vector3i &position);

    static void pair(Level &level, const Vector3i &position);
};
