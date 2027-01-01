#pragma once

#include "World/Level/Block/Block.h"
#include "Protocol/Types/ContainerType.h"

#include <memory>
#include <string>
#include <vector>

class BlockActor;
class BlockActorStore;
class ItemStack;
class Level;
class ServerNetworkHandler;

enum class ContainerBlockKind {
    Barrel,
    ShulkerBox,
    EnderChest,
    Hopper,
    Dispenser,
    Dropper,
    BrewingStand,
    Beacon,
    EnchantTable,
    Crafter,
    Campfire,
    Lectern,
    ChiseledBookshelf,
    DecoratedPot,
    Shelf
};

struct ContainerBlockDefinition {
    ContainerBlockKind mKind;
    const char *mBlockActorId;
    ContainerType mContainerType;
    bool mOpensWindow;
    bool mDropsContentsOnBreak;
};

class ContainerBlock : public Block {
public:
    explicit ContainerBlock(const Block &base);

    static bool matches(const std::string &identifier);

    const char *getBlockActorId() const override;

    static const ContainerBlockDefinition *findDefinition(const std::string &identifier);

    static bool isShulkerBoxItem(const ItemStack &item);

    static std::unique_ptr<BlockActor> createBlockActor(ContainerBlockKind kind);

    static bool ensureBlockActor(BlockActorStore &blockActors, const Vector3i &position, ContainerBlockKind kind);

    bool onInteractAt(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                      const BlockState &state, int face, const Vector3f &clickPosition) const override;

    bool onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                    const BlockState &state) const override;

    bool hearsActorsInside() const override;

    void onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                       const BlockState &state) const override;

    BlockState applyPlacementOrientation(const BlockState &state, const BlockPlacementContext &context) const override;

    void onPlaced(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position, const BlockState &state,
                  const ItemStack &usedItem, int blockFace) const override;

    void onPlacedInLevel(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;

    void onBroken(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                  const BlockState &state) const override;

    void onPlayerWillDestroy(ServerNetworkHandler &owner, ServerPlayer &player, Level &level,
                             const Vector3i &position, const BlockState &state) const override;

    bool onProjectileHit(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const BlockState &state,
                         ServerActor &projectile) const override;

    bool getDropsAt(Level &level, const Vector3i &position, const ItemStack &tool,
                    std::vector<BlockDrop> &drops) const override;

    void writeDropContents(Level &level, const Vector3i &position, ItemStack &item) const override;

    uint8_t getLiquidBlockedFaces(const BlockState &state) const override;

    int getComparatorSignal(Level &level, const Vector3i &position, const BlockState &state) const override;

    bool isReadByComparatorFrom(const BlockState &state, int direction) const override;

    void onRedstonePower(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                         const BlockState &state) const override;
};
