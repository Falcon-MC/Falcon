#include "World/Actor/AI/Goal/GiveItemsGoal.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/AllayActor.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"

#include <cmath>
#include <utility>

namespace {
    constexpr int32_t UPDATE_TICKS = 10;
    constexpr const char *CAKE = "minecraft:cake";

    int firstOccupiedSlot(const MobEquipment &equipment) {
        for (int slot = 0; slot < equipment.getInventorySize(); ++slot) {
            if (!equipment.getInventoryItem(slot).isAir())
                return slot;
        }
        return -1;
    }
}

GiveItemsGoal::GiveItemsGoal(float speed, float reach, float force, float verticalMultiplier,
                             std::string sound, std::shared_ptr<json::Value> onThrow, bool targetNoteBlock)
        : mSpeed(speed), mReachSquared(reach * reach), mForce(force), mVerticalMultiplier(verticalMultiplier),
          mSound(std::move(sound)), mOnThrow(std::move(onThrow)), mTargetNoteBlock(targetNoteBlock) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool GiveItemsGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    ServerPlayer *recipient = nullptr;
    return firstOccupiedSlot(mob.getEquipment()) >= 0 && _target(owner, mob, recipient).has_value();
}

std::optional<Vector3f> GiveItemsGoal::_target(ServerNetworkHandler &owner, MobActor &mob,
                                              ServerPlayer *&recipient) const {
    auto *allay = dynamic_cast<AllayActor *>(&mob);
    const auto note = allay == nullptr ? std::nullopt : allay->getFavoriteNoteBlock(owner);
    if (mTargetNoteBlock) {
        if (!note.has_value())
            return std::nullopt;
        return Vector3f((float) note->x + 0.5f, (float) note->y + 1.0f, (float) note->z + 0.5f);
    }
    if (note.has_value() && mob.getComponent("minecraft:behavior.go_and_give_items_to_noteblock") != nullptr)
        return std::nullopt;
    recipient = mob.getOwner(owner);
    if (recipient == nullptr)
        return std::nullopt;
    return recipient->getPosition();
}

void GiveItemsGoal::start(ServerNetworkHandler &, MobActor &) {
    mTicksUntilUpdate = 0;
}

void GiveItemsGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mTicksUntilUpdate > 0)
        return;
    mTicksUntilUpdate = UPDATE_TICKS;

    ServerPlayer *recipient = nullptr;
    const auto target = _target(owner, mob, recipient);
    MobEquipment &equipment = mob.getEquipment();
    const int slot = firstOccupiedSlot(equipment);
    if (!target.has_value() || slot < 0)
        return;

    if (VectorMath::distanceSquared(mob.getPosition(), *target) > mReachSquared) {
        mob.getNavigation().moveTo(*target, mSpeed);
        return;
    }

    mob.getNavigation().stop(mob);
    Vector3f release = mob.getPosition();
    release.y += mob.getSize().mHeight * 0.5f;
    Vector3f destination = *target;
    if (recipient != nullptr)
        destination.y += recipient->getEyeHeight() * 0.5f;
    const float distance = std::sqrt(VectorMath::distanceSquared(release, destination));
    Vector3f motion(0.0f, mForce, 0.0f);
    if (distance > 0.0001f) {
        const float scale = mForce / distance;
        motion = {(destination.x - release.x) * scale, (destination.y - release.y) * scale * mVerticalMultiplier,
                  (destination.z - release.z) * scale};
    }
    ItemStack items = equipment.getInventoryItem(slot);
    equipment.setInventoryItem(slot, ItemStack::air());
    if (owner.dropItem(owner.getLevelFor(mob), release, items, motion, ItemActorHandler::DROP_PICKUP_DELAY) == nullptr) {
        // the spawn events can move the mob to another world, which moves its equipment
        mob.getEquipment().setInventoryItem(slot, std::move(items));
        return;
    }
    ServerPlayer *friendly = mTargetNoteBlock ? mob.getOwner(owner) : nullptr;
    if (friendly != nullptr && items.mDefinition != nullptr && items.mDefinition->getIdentifier() == CAKE)
        PlayerAchievements::award(owner, *friendly, AchievementId::BirthdaySong);
    mob.playDefinitionSound(owner, mSound);
    EntityEvents::fireTriggers(owner, mob, mOnThrow.get(), recipient);
}

void GiveItemsGoal::stop(ServerNetworkHandler &, MobActor &mob) {
    mob.getNavigation().stop(mob);
}
