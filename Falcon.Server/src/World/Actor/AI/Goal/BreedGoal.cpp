#include "World/Actor/AI/Goal/BreedGoal.h"

#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/Passive/FoxActor.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <cmath>
#include <cstring>

namespace {
    const float SEARCH_RANGE_SQUARED = 64.0f;
    const float BREED_DISTANCE_SQUARED = 9.0f;
    const int32_t BREED_TICKS = 60;
    const int32_t REPATH_INTERVAL = 10;
    const float BABY_SCALE = 0.5f;
    const int32_t MIN_EXPERIENCE = 1;
    const int32_t MAX_EXPERIENCE = 7;

    const json::Value *mateEntry(const MobActor &mob, const std::string &mate) {
        const json::Value *breedable = mob.getComponent("minecraft:breedable");
        const json::Value *breedsWith = breedable == nullptr ? nullptr : breedable->get("breeds_with");
        if (breedsWith == nullptr)
            return nullptr;

        if (breedsWith->isArray()) {
            for (const std::unique_ptr<json::Value> &entry: breedsWith->mArray) {
                const json::Value *type = entry->get("mate_type");
                if (type != nullptr && type->string() == mate)
                    return entry.get();
            }
            return nullptr;
        }

        const json::Value *type = breedsWith->get("mate_type");
        if (type != nullptr)
            return type->string() == mate ? breedsWith : nullptr;

        return breedsWith->get(mate);
    }

    bool canMateWith(const MobActor &mob, const MobActor &other) {
        const json::Value *breedable = mob.getComponent("minecraft:breedable");
        if (breedable == nullptr || breedable->get("breeds_with") == nullptr)
            return std::strcmp(mob.getIdentifier(), other.getIdentifier()) == 0;

        return mateEntry(mob, other.getIdentifier()) != nullptr;
    }
}

BreedGoal::BreedGoal(float speed) : mSpeed(speed) {
    setRequiredControlFlags((uint8_t) GoalControlFlag::Move | (uint8_t) GoalControlFlag::Look);
}

MobActor *BreedGoal::_partner(ServerNetworkHandler &owner) const {
    return dynamic_cast<MobActor *>(owner.getActor(mPartnerId));
}

MobActor *BreedGoal::_findPartner(ServerNetworkHandler &owner, const MobActor &mob) const {
    MobActor *nearest = nullptr;
    float nearestDistance = SEARCH_RANGE_SQUARED;

    owner.forEachActorNear(mob.getPosition(), std::sqrt(SEARCH_RANGE_SQUARED), [&](ServerActor &actor) {
        MobActor *candidate = dynamic_cast<MobActor *>(&actor);
        if (candidate == nullptr || candidate == &mob || !candidate->isAlive() || !candidate->isInLove()
            || !candidate->sharesLevelWith(mob) || !canMateWith(mob, *candidate))
            return;

        const float distance = mob.distanceSquaredTo(*candidate);
        if (distance < nearestDistance) {
            nearest = candidate;
            nearestDistance = distance;
        }
    });
    return nearest;
}

bool BreedGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (!mob.isInLove())
        return false;

    const json::Value *breedable = mob.getComponent("minecraft:breedable");
    const json::Value *allowSitting = breedable == nullptr ? nullptr : breedable->get("allow_sitting");
    if (mob.isSitting() && (allowSitting == nullptr || !allowSitting->boolean(false)))
        return false;

    const MobActor *partner = _findPartner(owner, mob);
    if (partner == nullptr)
        return false;

    mPartnerId = partner->getUniqueId();
    return true;
}

bool BreedGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const MobActor *partner = _partner(owner);
    return mob.isInLove() && partner != nullptr && partner->isAlive() && partner->isInLove() && mLoveTime < BREED_TICKS;
}

void BreedGoal::start(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    (void) mob;
    mLoveTime = 0;
}

void BreedGoal::stop(ServerNetworkHandler &owner, MobActor &mob) {
    (void) owner;
    mPartnerId = 0;
    mLoveTime = 0;
    mob.getNavigation().stop(mob);
}

void BreedGoal::tick(ServerNetworkHandler &owner, MobActor &mob) {
    MobActor *partner = _partner(owner);
    if (partner == nullptr)
        return;

    mob.getLookControl().setLookAt(partner->getPosition());
    if (mLoveTime % REPATH_INTERVAL == 0)
        mob.getNavigation().moveTo(partner->getPosition(), mSpeed);

    ++mLoveTime;
    if (mLoveTime >= BREED_TICKS && mob.distanceSquaredTo(*partner) < BREED_DISTANCE_SQUARED)
        _breed(owner, mob, *partner);
}

void BreedGoal::_breed(ServerNetworkHandler &owner, MobActor &mob, MobActor &partner) {
    std::string babyType = mob.getIdentifier();
    const json::Value *entry = mateEntry(mob, partner.getIdentifier());
    const json::Value *baby = entry == nullptr ? nullptr : entry->get("baby_type");
    if (baby != nullptr && baby->isString())
        babyType = baby->mString;

    mob.finishBreeding(owner);
    partner.finishBreeding(owner);

    // a refused baby still ends the love mode: otherwise the pair asks again every tick
    EventSignal<ActorBreedBeforeEvent> &breed = owner.getEventBus().before().mActorBreed;
    if (breed.hasSubscribers()) {
        ActorBreedBeforeEvent event(mob, partner, babyType);
        breed.emit(event);
        if (event.isCancelled())
            return;
    }

    Level &level = owner.getLevelFor(mob);
    const auto *breedable = mob.getComponent("minecraft:breedable");
    const auto *pregnancy = breedable == nullptr ? nullptr : breedable->get("causes_pregnancy");
    if (pregnancy != nullptr && pregnancy->boolean(false)) {
        const auto *event = entry == nullptr ? nullptr : entry->get("breed_event");
        EntityEvents::fireTrigger(owner, mob, event == nullptr ? entry : event, &partner);
    } else {
        ServerActor *child = owner.spawnBabyActor(level, babyType, mob.getPosition(), BABY_SCALE);
        if (MobActor *childMob = dynamic_cast<MobActor *>(child)) {
            childMob->setParent(mob.getRuntimeId());
            childMob->inheritOwner(owner, mob, partner);
            childMob->inheritVariant(mob, partner);
            childMob->startDefinition(owner);
            childMob->inheritColor(owner, mob, partner);
        auto *fox = dynamic_cast<FoxActor *>(childMob);
        const auto *parentFox = dynamic_cast<const FoxActor *>(&mob);
        if (fox != nullptr && parentFox != nullptr)
            fox->inheritTrust(*parentFox, dynamic_cast<const FoxActor *>(&partner));
        }
    }
    const int experience = mob.getBreedingExperience();
    owner.spawnExperienceOrbs(level, mob.getPosition(),
                              experience >= 0 ? experience : MobActor::randomRange(MIN_EXPERIENCE, MAX_EXPERIENCE));
}
