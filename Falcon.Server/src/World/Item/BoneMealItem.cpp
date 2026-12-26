#include "World/Item/BoneMealItem.h"

#include "World/Item/ItemClassRegistry.h"

FALCON_REGISTER_ITEM(BoneMealItem, 100);

#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/CropBlock.h"
#include "World/Level/Block/NyliumBlock.h"
#include "World/Level/Block/BigDripleafBlock.h"
#include "World/Level/Block/SaplingBlock.h"
#include "World/Level/Block/SmallDripleafBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Inventory/InventoryManager.h"
#include "World/Inventory/PlayerInventory.h"
#include "World/Level/LevelGen/Feature/BlockManager.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/LevelGen/Overworld/Feature/Tree/LegacyTallGrass.h"
#include "World/Level/LevelGen/Random/SimpleRandom.h"
#include "World/Level/Level.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Types/StartGameTypes.h"
#include "Core/Math/VectorMath.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/DispenseSource.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <chrono>
#include <cmath>
#include <string>
#include <vector>

namespace {
    const int32_t BONE_MEAL_USE_EVENT = 2005;
    const char *const SOUND_DISPENSE_FAIL = "block.click.fail";
    // the extra data the game sends with the dispenser's failed bone meal click
    const int32_t FAIL_SOUND_DATA = 1000;

    int64_t randomSeed() {
        return (int64_t) std::chrono::steady_clock::now().time_since_epoch().count();
    }

    using VectorMath::centerOf;

    class TrackingBlockManager : public BlockManager {
    public:
        TrackingBlockManager(Level &level, ServerPlayer *player) : BlockManager(level), mLevel(level), mPlayer(player) {}

        void setBlockStateAt(int32_t x, int32_t y, int32_t z, const BlockState &state) override {
            if (!BlockChangeSystem::allows(mLevel, Vector3i(x, y, z), state, BlockChangeCause::Grow, nullptr, mPlayer))
                return;

            BlockManager::setBlockStateAt(x, y, z, state);
            mChanged.push_back(Vector3i(x, y, z));
        }

        const std::vector<Vector3i> &getChanged() const {
            return mChanged;
        }

    private:
        Level &mLevel;
        ServerPlayer *mPlayer;
        std::vector<Vector3i> mChanged;
    };

    bool applyManager(ServerNetworkHandler &owner, Level &level, TrackingBlockManager &manager) {
        if (manager.getChanged().empty())
            return false;

        const std::vector<Vector3i> changed = manager.getChanged();
        manager.applySubChunkUpdate();

        for (const Vector3i &position: changed) {
            const BlockState state = level.getBlockState(position.x, position.y, position.z);
            BlockActionHandler::broadcastBlockUpdate(owner, level, position, state);
        }

        return true;
    }
}

BoneMealItem::BoneMealItem(const Item &base) : Item(base) {}

bool BoneMealItem::matches(const std::string &identifier) {
    return identifier == "minecraft:bone_meal" || identifier == "minecraft:rapid_fertilizer";
}

bool BoneMealItem::isRapid() const {
    return getIdentifier() == "minecraft:rapid_fertilizer";
}

bool BoneMealItem::applyToGrass(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                ServerPlayer *player) {
    if (level.getBlockState(position.x, position.y + 1, position.z).mName != BlockNames::AIR)
        return false;

    TrackingBlockManager manager(level, player);
    SimpleRandom random(randomSeed());
    LegacyTallGrass::growGrass(manager, position.x, position.y, position.z, random);

    return applyManager(owner, level, manager);
}

bool BoneMealItem::applyToNylium(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                 const BlockState &state, ServerPlayer *player) {
    const Vector3i above(position.x, position.y + 1, position.z);
    if (level.getBlockState(above.x, above.y, above.z).mName != BlockNames::AIR)
        return false;

    const bool crimson = state.mName == "minecraft:crimson_nylium";
    const int roll = RandomTickSystem::nextInt(10);

    std::string grown;
    if (roll == 0)
        grown = crimson ? "minecraft:crimson_fungus" : "minecraft:warped_fungus";
    else
        grown = crimson ? "minecraft:crimson_roots" : "minecraft:warped_roots";

    return BlockChangeSystem::change(level, above, BlockState(grown), BlockChangeCause::Grow, false, player);
}

// the 26 blocks around but the one right below, either colour when both are there
bool BoneMealItem::applyToNetherrack(Level &level, const Vector3i &position, ServerPlayer *player) {
    if (DecorationSupport::isFullBlock(level.getBlockState(position.x, position.y + 1, position.z)))
        return false;

    bool crimson = false;
    bool warped = false;
    for (int32_t dx = -1; dx <= 1; ++dx) {
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dz = -1; dz <= 1; ++dz) {
                const BlockState *side = level.peekBlockPtr(position.x + dx, position.y + dy, position.z + dz);
                if (side == nullptr || (dx == 0 && dy == -1 && dz == 0))
                    continue;
                crimson = crimson || side->mName == BlockNames::CRIMSON_NYLIUM;
                warped = warped || side->mName == BlockNames::WARPED_NYLIUM;
            }
        }
    }
    if (!crimson && !warped)
        return false;
    if (crimson && warped)
        crimson = RandomTickSystem::nextInt(2) == 0;
    return BlockChangeSystem::change(level, position,
                                     BlockState(crimson ? BlockNames::CRIMSON_NYLIUM : BlockNames::WARPED_NYLIUM),
                                     BlockChangeCause::Grow, true, player);
}

bool BoneMealItem::fertilize(ServerNetworkHandler &owner, Level &level, const Vector3i &position, bool rapid,
                             ServerPlayer *player) {
    const BlockState state = level.getBlockState(position.x, position.y, position.z);
    if (const auto *crop = VanillaBlocks::getAs<CropBlock>(state.mName))
        return crop->growBy(level, position, state, rapid ? RAPID_CROP_GROWTH : 2 + RandomTickSystem::nextInt(3),
                            player);
    if (state.mName == BlockNames::GRASS_BLOCK)
        return applyToGrass(owner, level, position, player);
    if (NyliumBlock::matches(state.mName))
        return applyToNylium(owner, level, position, state, player);
    // no class of its own: explosions and updates go quicker over a plain block
    if (state.mName == BlockNames::NETHERRACK)
        return applyToNetherrack(level, position, player);
    const Block *block = VanillaBlocks::fromState(state);
    if (const auto *sapling = dynamic_cast<const SaplingBlock *>(block))
        return sapling->fertilize(level, position, state, player, rapid);
    if (const auto *leaf = dynamic_cast<const BigDripleafBlock *>(block))
        return leaf->fertilize(owner, level, position, player);
    if (const auto *leaf = dynamic_cast<const SmallDripleafBlock *>(block))
        return leaf->fertilize(owner, level, position, state, player);
    return block != nullptr && block->onFertilizedBy(owner, level, position, state, player, rapid);
}

bool BoneMealItem::getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const {
    (void) face;
    changed = clicked;
    return true;
}

bool BoneMealItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                                const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const {
    (void) face;
    (void) clickPosition;

    if (player.isSpectator())
        return false;

    Level &level = owner.getLevelFor(player);
    if (!fertilize(owner, level, blockPosition, isRapid(), &player))
        return false;

    player.startItemCooldown(item, owner.getCurrentTick(), USE_COOLDOWN_TICKS);

    owner.broadcastLevelEvent(level, BONE_MEAL_USE_EVENT, centerOf(blockPosition), 0);

    player.consumeOneHeldItem();

    return true;
}

bool BoneMealItem::fertilizeBlock(ServerNetworkHandler &owner, Level &level, const Vector3i &position) const {
    if (!fertilize(owner, level, position, isRapid()))
        return false;

    owner.broadcastLevelEvent(level, BONE_MEAL_USE_EVENT, centerOf(position), 0);
    return true;
}

// BoneMealItem::dispense: the block the dispense position is in; a block that takes
// no bone meal keeps the item with block.click.fail, and the dispense still counts as done
bool BoneMealItem::dispense(const DispenseSource &source) const {
    const Vector3i target((int32_t) std::floor(source.mPosition.x), (int32_t) std::floor(source.mPosition.y),
                          (int32_t) std::floor(source.mPosition.z));
    if (!fertilize(source.mOwner, source.mLevel, target, isRapid())) {
        source.mOwner.playLevelSound(source.mLevel, SOUND_DISPENSE_FAIL, source.mPosition, ":", FAIL_SOUND_DATA);
        return true;
    }

    source.playClick();
    source.mOwner.broadcastLevelEvent(source.mLevel, BONE_MEAL_USE_EVENT,
                                      Vector3f((float) target.x, (float) target.y, (float) target.z), 0);
    source.removeOne();
    return true;
}
