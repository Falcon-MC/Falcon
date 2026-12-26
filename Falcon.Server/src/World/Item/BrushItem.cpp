#include "World/Item/BrushItem.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/BlockStateHasher.h"
#include "World/Actor/Component/BrushEffectsCooldownComponent.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/ItemClassRegistry.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/BrushableBlockActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockPaletteRegistry.h"
#include "World/Level/Level.h"

FALCON_REGISTER_ITEM(BrushItem, 135);

namespace {
    // a stroke queues the block tick checking for a pause
    const int32_t RESET_CHECK_DELAY = 40;
    // the brushing sound repeats at most this often per player
    const int64_t SOUND_INTERVAL = 8;
}

BrushItem::BrushItem(const Item &base) : Item(base) {}

bool BrushItem::matches(const std::string &identifier) {
    return identifier == "minecraft:brush";
}

// any block takes the brush; only a brushable one counts the strokes
bool BrushItem::getChangedBlock(const Vector3i &clicked, int32_t face, Vector3i &changed) const {
    (void) face;
    changed = clicked;
    return true;
}

bool BrushItem::onUseOnBlock(ServerNetworkHandler &owner, ServerPlayer &player, const ItemStack &item,
                             const Vector3i &blockPosition, int32_t face, const Vector3f &clickPosition) const {
    (void) item;
    (void) clickPosition;
    Level &level = owner.getLevelFor(player);
    const BlockState clicked = level.getBlockState(blockPosition.x, blockPosition.y, blockPosition.z);
    if (clicked.mName == BlockNames::AIR)
        return false;

    const int64_t tick = owner.getCurrentTick();
    BrushableBlockActor *actor = level.getBlockActors().find<BrushableBlockActor>(blockPosition);
    bool rollLoot = false;
    if (actor != nullptr && face >= 0 && face < 6 && actor->stroke(tick, (uint8_t) face, rollLoot)) {
        if (rollLoot)
            actor->unpackLoot(owner);
        level.scheduleUpdate(blockPosition, RESET_CHECK_DELAY);
        if (actor->getBrushCount() >= BrushableBlockActor::BRUSHES_TO_COMPLETE) {
            actor->complete(owner, level);
            owner.damagePlayerHeldItem(player, 1);
            if (player.getInventory().getItemInHand().isAir())
                return true;
        } else {
            actor->sync(owner, level);
        }
    }

    // the game holds the brush as an item use on any block it touches, the same as eating
    if (!player.getFlags().get(ActorFlag::UsingItem)) {
        const ItemStack &held = player.getInventory().getItemInHand();
        owner.startItemUse(player, held, getUseDuration(held));
    }

    int64_t &next = player.getBrushCooldown().mTick;
    if (tick > next) {
        // the default state of the clicked block, not its current one
        const Tag *defaults = BlockPaletteRegistry::getInstance().getDefaultStates(clicked.mName);
        const BlockState sound = defaults != nullptr ? BlockState(clicked.mName, *defaults) : clicked;
        owner.playBlockSound(level, "brush",
                             Vector3f((float) blockPosition.x + 0.5f, (float) blockPosition.y + 0.5f,
                                      (float) blockPosition.z + 0.5f),
                             (int32_t) BlockStateHasher::hash(sound.mName, sound.mStates));
        next = tick + SOUND_INTERVAL;
    }
    return true;
}
