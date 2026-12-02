#pragma once

#include "World/Inventory/ChemistryRecipes.h"
#include "World/Level/Block/Block.h"
#include "Protocol/Types/ContainerType.h"

#include <string>

// the compound creator, element constructor, lab table and material reducer: their screens open only in a world
// with Education Edition features
class ChemistryTableBlock final : public Block {
public:
    explicit ChemistryTableBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    // the screen the table opens
    static ContainerType containerTypeOf(const std::string &identifier);

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    const char *getBlockActorId() const override;

    // a lab table's combine: its viewers see the reaction and the product comes out on top
    static void react(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const ChemistryRecipes::Reaction &reaction);
};
