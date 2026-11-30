#pragma once

#include "World/Level/Block/Actor/BlockActor.h"
#include "World/Level/Block/Inventory/SimpleContainerInventory.h"

#include <optional>
#include <string>

struct CustomBlockDefinition;

// the block actor of a pack block declaring minecraft:block_entity
class DataDrivenBlockActor final : public BlockActor {
public:
    static constexpr const char *BLOCK_ACTOR_ID = "DataDriven";

    // the slot_count range of the component's container
    static constexpr int MIN_SLOTS = 1;
    static constexpr int MAX_SLOTS = 54;

    const char *getBlockActorId() const override {
        return BLOCK_ACTOR_ID;
    }

    Tag saveNbt() const override;

    Tag getSpawnCompound() const override;

    void loadNbt(const Tag &data, const PacketCodecContext &context) override;

    Container *getContainer() override {
        return mContainer.has_value() ? &*mContainer : nullptr;
    }

    // gone with its block: a pack block has no class to remove it when broken or replaced
    bool tick(ServerNetworkHandler &owner) override;

    // the block's actor, made as the block declares it when missing; null when the block declares none
    static DataDrivenBlockActor *attach(Level &level, const Vector3i &position, const BlockState &state);

    // the container and title the block declares now: items past its slots are dropped, as the game does
    void configure(const CustomBlockDefinition &block);

    // the items out of the container, around the block: the block was broken
    void dropContents(ServerNetworkHandler &owner, Level &level);

    const std::optional<std::string> &getTitle() const {
        return mTitle;
    }

private:
    std::optional<SimpleContainerInventory> mContainer;
    std::optional<std::string> mTitle;
};
