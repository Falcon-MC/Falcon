#pragma once

#include "World/Item/Item.h"

#include <string>

class BlockState;
struct CustomItemDefinition;

class SpawnEggItem : public Item {
public:
    explicit SpawnEggItem(const Item &base);

    // the actor an egg item spawns; empty for an item that is no egg
    static std::string spawnedActorOf(const std::string &itemIdentifier);

    // the egg item named after an actor; the item may not exist
    static std::string eggOf(const std::string &actorIdentifier);

    bool onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                      const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const override;

    bool dispense(const DispenseSource &source) const override;

    static bool useEntityPlacer(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                const CustomItemDefinition &placer, const Vector3i &position, const BlockState &block,
                                const Vector3f &spawnPosition);

    static bool dispenseEntityPlacer(const DispenseSource &source, const CustomItemDefinition &placer,
                                     const Vector3i &front);
};
