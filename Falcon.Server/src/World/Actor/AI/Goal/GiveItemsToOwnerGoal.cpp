#include "World/Actor/AI/Goal/GiveItemsToOwnerGoal.h"

#include "Core/Math/VectorMath.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <cmath>
#include <utility>

namespace {
    constexpr int32_t UPDATE_TICKS = 10;

    int firstOccupiedSlot(const MobEquipment &equipment) {
        for (int slot = 0; slot < equipment.getInventorySize(); ++slot) {
            if (!equipment.getInventoryItem(slot).isAir())
                return slot;
        }
        return -1;
    }
}

GiveItemsToOwnerGoal::GiveItemsToOwnerGoal(float speed, float reach, float force, float verticalMultiplier,
                                         std::string sound, std::shared_ptr<json::Value> onThrow)
        : mSpeed(speed), mReachSquared(reach * reach), mForce(force), mVerticalMultiplier(verticalMultiplier),
          mSound(std::move(sound)), mOnThrow(std::move(onThrow)) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

bool GiveItemsToOwnerGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    return firstOccupiedSlot(mob.getEquipment()) >= 0 && mob.getOwner(owner) != nullptr;
}

void GiveItemsToOwnerGoal::start(ServerNetworkHandler &, MobActor &) {
    mTicksUntilUpdate = 0;
}

void GiveItemsToOwnerGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    if (--mTicksUntilUpdate > 0)
        return;
    mTicksUntilUpdate = UPDATE_TICKS;

    ServerPlayer *player = mob.getOwner(owner);
    MobEquipment &equipment = mob.getEquipment();
    const int slot = firstOccupiedSlot(equipment);
    if (player == nullptr || slot < 0)
        return;

    const Vector3f &target = player->getPosition();
    mob.getLookControl().setLookAt(target);
    if (mob.distanceSquaredTo(*player) > mReachSquared) {
        mob.getNavigation().moveTo(target, mSpeed);
        return;
    }

    mob.getNavigation().stop(mob);
    Vector3f release = mob.getPosition();
    release.y += mob.getSize().mHeight * 0.5f;
    Vector3f destination = target;
    destination.y += player->getEyeHeight() * 0.5f;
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
        equipment.setInventoryItem(slot, std::move(items));
        return;
    }
    mob.playDefinitionSound(owner, mSound);
    EntityEvents::fireTriggers(owner, mob, mOnThrow.get(), player);
}

void GiveItemsToOwnerGoal::stop(ServerNetworkHandler &, MobActor &mob) {
    mob.getNavigation().stop(mob);
    mob.getLookControl().clear();
}
