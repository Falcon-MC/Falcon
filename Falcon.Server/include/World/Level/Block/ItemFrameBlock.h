#pragma once

#include "World/Level/Block/Block.h"

#include <memory>
#include <string>

class BlockActor;
class ItemStack;
class Level;
class ServerNetworkHandler;

class ItemFrameBlock : public Block {
public:
    explicit ItemFrameBlock(const Block &base);

    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;

    static bool isGlow(const std::string &identifier);

    static std::unique_ptr<BlockActor> createBlockActor(const std::string &identifier);

    // a script's change of the framed item and its rotation; drop: the item it held falls into the world first.
    // The map state and the clients follow; false without a frame there
    static bool setFramed(ServerNetworkHandler &owner, Level &level, const Vector3i &position, ItemStack item,
                          int rotation, bool drop);

    bool canPlaceAt(Level &level, const Vector3i &position, int blockFace) const override;

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    bool onPunch(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                 const BlockState &state) const override;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool isReadByComparatorFrom(const BlockState &state, int direction) const override;
};
