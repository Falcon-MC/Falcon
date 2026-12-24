#include "World/Level/Block/SweetBerryBushBlock.h"

#include "Core/Math/VectorMath.h"
#include "World/Actor/Actor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/VanillaItems.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/PlantBlock.h"
#include "World/Level/Block/PlantGrowthHelpers.h"
#include "World/Level/Block/Systems/BlockChangeSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/LevelGen/Overworld/Feature/Decoration/DecorationSupport.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"

#include <string_view>

FALCON_REGISTER_BLOCK(SweetBerryBushBlock, 318);

using namespace PlantGrowthHelpers;

namespace {
    const char *GROWTH = "growth";
    const int32_t MAX_BERRY_GROWTH = 3;
    const int32_t MIN_PICK_GROWTH = 2;
    const int32_t PICKED_GROWTH = 1;
    const int32_t BERRY_GROWTH_CHANCE = 5;
    const int32_t BERRY_MIN_LIGHT = 9;
    const Vector3f STUCK_MULTIPLIER(0.8f, 0.75f, 0.8f);
    const char *const PICK_SOUND = "block.sweet_berry_bush.pick";

    bool isFertilizer(const ItemStack &item) {
        if (item.isAir() || item.mDefinition == nullptr)
            return false;
        const Item *type = VanillaItems::fromIdentifier(item.mDefinition->getIdentifier());
        return type != nullptr && type->isFertilizer();
    }
}

bool SweetBerryBushBlock::matches(const std::string &identifier) {
    return identifier == "minecraft:sweet_berry_bush";
}

bool SweetBerryBushBlock::onInteract(ServerNetworkHandler &owner, ServerPlayer &player, const Vector3i &position,
                                     const BlockState &state) const {
    const int32_t growth = state.mStates.getInt(GROWTH, 0);
    if (growth < MIN_PICK_GROWTH)
        return false;
    // bone meal grows a bush that is not full instead of picking it
    if (growth < MAX_BERRY_GROWTH && isFertilizer(player.getInventory().getItemInHand()))
        return false;

    Level &level = owner.getLevelFor(player);
    if (level.getGameRules().getBool("dotiledrops"))
        BlockActionHandler::spawnBlockDrops(owner, level, position, state, ItemStack::air());
    level.setBlock(position, DecorationSupport::withState(state, GROWTH, PICKED_GROWTH), true);
    owner.playLevelSound(level, PICK_SOUND, VectorMath::centerOf(position));
    level.postGameEvent(GameEvents::BLOCK_CHANGE, VectorMath::centerOf(position), &player);
    return true;
}

void SweetBerryBushBlock::onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                                        const BlockState &state) const {
    const std::string_view name = actor.getIdentifier();
    if (name == "minecraft:fox" || name == "minecraft:bee")
        return;

    actor.makeStuckInBlock(STUCK_MULTIPLIER);
    if (state.mStates.getInt(GROWTH, 0) > 0) {
        actor.resetFallDistance();
        owner.hurtActor(actor, 1.0f, "death.attack.sweetBerry", position);
    }
}

void SweetBerryBushBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                       const BlockState &state) const {
    (void) owner;

    const int32_t growth = state.mStates.getInt(GROWTH, 0);
    if (growth >= MAX_BERRY_GROWTH || RandomTickSystem::nextInt(BERRY_GROWTH_CHANCE) != 0)
        return;

    if (RandomTickSystem::getFullLight(level, above(position)) < BERRY_MIN_LIGHT)
        return;

    BlockChangeSystem::change(level, position, DecorationSupport::withState(state, GROWTH, growth + 1),
                              BlockChangeCause::Grow, true);
}

bool SweetBerryBushBlock::getStuckMultiplier(const Actor &actor, Vector3f &multiplier) const {
    (void) actor;
    multiplier = STUCK_MULTIPLIER;
    return true;
}

bool SweetBerryBushBlock::getDrops(const BlockState &state, const ItemStack &, int32_t fortune,
                                   std::vector<BlockDrop> &drops) const {
    const int growth = state.mStates.getInt(GROWTH);
    if (growth >= 2)
        drops.push_back({"minecraft:sweet_berries",
                         growth - 1 + RandomTickSystem::nextInt(2) + RandomTickSystem::nextInt(fortune + 1)});
    return true;
}

bool SweetBerryBushBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    (void) state;
    return PlantBlock::isSupported(level, position, PlantSupport::Dirt);
}

bool SweetBerryBushBlock::onFertilizedBy(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                         const BlockState &state, ServerPlayer *player, bool rapid) const {
    (void) owner;
    const int32_t growth = state.mStates.getInt(GROWTH, 0);
    if (growth >= MAX_BERRY_GROWTH)
        return false;
    const bool ripens = rapid || (player != nullptr && player->isCreative());
    const BlockState grown = DecorationSupport::withState(state, GROWTH, ripens ? MAX_BERRY_GROWTH : growth + 1);
    return BlockChangeSystem::change(level, position, grown, BlockChangeCause::Grow, true, player);
}
