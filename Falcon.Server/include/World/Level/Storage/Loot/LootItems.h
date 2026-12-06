#pragma once

#include "World/Level/Storage/Loot/LootContext.h"
#include "Protocol/Types/ItemStack.h"

#include <random>
#include <vector>

class BlockState;
class Container;
class Level;
class LootTable;
class ServerNetworkHandler;
struct Vector3i;

class LootItems {
public:
    struct PlacedDrop {
        int32_t mSlot = 0;
        LootDrop mDrop;
    };

    static ItemStack toItemStack(ServerNetworkHandler &owner, const LootDrop &drop);

    // the game's draw order: stacks split, then items and slots shuffle
    static std::vector<PlacedDrop> distribute(std::vector<LootDrop> drops, std::vector<int32_t> freeSlots,
                                              std::mt19937 &random);

    static void fillContainer(ServerNetworkHandler &owner, Container &container, const std::vector<LootDrop> &drops,
                              std::mt19937 &random);

    // the table rolled once, the tool's looting raising it; empty stacks left out
    static std::vector<ItemStack> roll(ServerNetworkHandler &owner, const LootTable &table, const ItemStack &tool);

    // what the block drops broken with the tool; false when the tool cannot harvest it. level null: nothing read
    // from a block actor
    static bool blockLoot(ServerNetworkHandler &owner, Level *level, const Vector3i &position, const BlockState &state,
                          const ItemStack &tool, std::vector<ItemStack> &items);
};
