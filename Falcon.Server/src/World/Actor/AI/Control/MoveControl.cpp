#include "World/Actor/AI/Control/MoveControl.h"

#include "World/Actor/AI/Control/MoveControlKind.h"
#include "World/Actor/Mob/MobActor.h"

void MoveControl::setWantedPosition(const Vector3f &position, float speed) {
    mWantedPosition = position;
    mSpeed = speed;
    mHasWanted = true;
}

void MoveControl::setDefinition(const std::optional<EntityDefinitions::MovementControl> &definition) {
    if (mDefinition == definition)
        return;

    *this = MoveControl();
    mDefinition = definition;
    if (definition.has_value())
        mKind = MoveControlKind::create(*definition);
}

void MoveControl::tick(ServerNetworkHandler &owner, MobActor &mob, JumpControl &jumpControl) {
    if (mKind != nullptr && !mob.isImmobile())
        mKind->tick(owner, mob, *this, jumpControl);
}

float MoveControl::movementOf(const MobActor &mob) {
    return mob.getMovementSpeed() * mob.getMovementSpeedMultiplier() * mob.getMovementModifierScale();
}
