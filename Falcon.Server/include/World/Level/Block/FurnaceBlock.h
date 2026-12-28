#pragma once

#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockTypeIds.h"
#include "World/Level/Block/Inventory/FurnaceInventory.h"

#include "Core/Math/Vector3i.h"
#include "Protocol/Types/ContainerType.h"

class ServerNetworkHandler;
class ServerPlayer;

class FurnaceBlock final : public Block {
public:
    FurnaceBlock() : Block(BlockTypeIds::FURNACE, "minecraft:furnace", "Furnace") {}

    explicit FurnaceBlock(const Block &block) : Block(block) {}

    static bool matches(const BlockState &state);
    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;
    static FurnaceKind kind(const BlockState &state);
    static ContainerType containerType(const BlockState &state);

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;

    // the lit furnace only
    bool seatsPet(Level &level, const Vector3i &position, const BlockState &state) const override;

    int getFuelTime() const {
        return 0;
    }
};
