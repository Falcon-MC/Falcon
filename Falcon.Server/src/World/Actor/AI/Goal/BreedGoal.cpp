#include "World/Actor/AI/Goal/BreedGoal.h"

#include "World/Actor/Definition/EntityEvents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Mob/MobOffspring.h"
#include "World/Actor/Mob/Passive/MuleActor.h"
#include "World/Actor/Player/PlayerAchievements.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockPlacementFilter.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"
#include "Core/Event/EventBus.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

namespace {
    const float SEARCH_RANGE = 8.0f;
    const int32_t BREED_TICKS = 60;
    const int32_t REPATH_INTERVAL = 10;
    // small mobs breed within this gap between their half sizes, larger ones within the other between their boxes
    const float SMALL_BREED_GAP = 0.6f;
    const float LARGE_BREED_GAP = 0.4f;
    const float SMALL_HALF_SIZE = 0.5f;
    const int32_t MAX_BABIES = 16;
    const int32_t MIN_EXPERIENCE = 1;
    const int32_t MAX_EXPERIENCE = 7;
    const char *const CANT_BREED_SOUND = "cant_breed";

    std::mt19937 &breedRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    bool canMateWith(const EntityDefinitions::Breedable *breedable, const MobActor &mob, const MobActor &other) {
        if (breedable == nullptr || !breedable->mHasMateRules)
            return std::strcmp(mob.getIdentifier(), other.getIdentifier()) == 0;

        return breedable->findMate(other.getIdentifier()) != nullptr;
    }

    bool sitsOut(const MobActor &mob) {
        const auto *breedable = mob.getBreedable();
        return mob.isSitting() && (breedable == nullptr || !breedable->mAllowSitting);
    }

    float halfSizeOf(const MobActor &mob) {
        const ActorSize size = mob.getSize();
        return std::max(size.mWidth, size.mHeight) * 0.5f;
    }

    bool isCloseEnough(const MobActor &mob, const MobActor &partner) {
        const float half = halfSizeOf(mob);
        const float partnerHalf = halfSizeOf(partner);
        if (half >= SMALL_HALF_SIZE || partnerHalf >= SMALL_HALF_SIZE)
            return mob.boxDistanceTo(partner) <= LARGE_BREED_GAP;
        return std::sqrt(mob.distanceSquaredTo(partner)) - (half + partnerHalf) <= SMALL_BREED_GAP;
    }

    ServerPlayer *breederOf(ServerNetworkHandler &owner, const MobActor &mob, const MobActor &partner) {
        auto *breeder = dynamic_cast<ServerPlayer *>(owner.getEntity(mob.getLoveCause()));
        return breeder != nullptr ? breeder : dynamic_cast<ServerPlayer *>(owner.getEntity(partner.getLoveCause()));
    }

    bool hasEnvironment(Level &level, const Vector3f &position,
                        const EntityDefinitions::Breedable::Environment &environment) {
        const auto low = [&environment](float value) { return (int32_t) std::floor(value - environment.mRadius); };
        const auto high = [&environment](float value) { return (int32_t) std::floor(value + environment.mRadius); };
        int32_t found = 0;
        for (int32_t y = low(position.y); y <= high(position.y) && found < environment.mCount; ++y) {
            for (int32_t x = low(position.x); x <= high(position.x); ++x) {
                for (int32_t z = low(position.z); z <= high(position.z); ++z) {
                    const BlockState *block = level.peekBlockPtr(x, y, z);
                    if (block != nullptr
                        && std::any_of(environment.mBlocks.begin(), environment.mBlocks.end(),
                                       [block](const auto &match) {
                                           return BlockPlacementFilter::matches(match, *block);
                                       }))
                        ++found;
                }
            }
        }
        return found >= environment.mCount;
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
    float nearestDistance = 0.0f;
    const auto *breedable = mob.getBreedable();

    // the box around the mob, 8 blocks out on every side: the radius covers its corners
    owner.forEachActorNear(mob.getPosition(), SEARCH_RANGE * std::sqrt(3.0f), [&](ServerActor &actor) {
        MobActor *candidate = dynamic_cast<MobActor *>(&actor);
        if (candidate == nullptr || candidate == &mob || !candidate->isAlive() || !candidate->isInLove()
            || !candidate->sharesLevelWith(mob) || !canMateWith(breedable, mob, *candidate)
            || candidate->isTamed() != mob.isTamed() || sitsOut(*candidate))
            return;
        const Vector3f &from = mob.getPosition();
        const Vector3f &to = candidate->getPosition();
        if (std::fabs(to.x - from.x) > SEARCH_RANGE || std::fabs(to.y - from.y) > SEARCH_RANGE
            || std::fabs(to.z - from.z) > SEARCH_RANGE)
            return;

        const float distance = mob.distanceSquaredTo(*candidate);
        if (nearest == nullptr || distance < nearestDistance) {
            nearest = candidate;
            nearestDistance = distance;
        }
    });
    return nearest;
}

bool BreedGoal::canUse(ServerNetworkHandler &owner, MobActor &mob) {
    if (!mob.isInLove() || sitsOut(mob))
        return false;

    const MobActor *partner = _findPartner(owner, mob);
    if (partner == nullptr)
        return false;

    mPartnerId = partner->getUniqueId();
    return true;
}

bool BreedGoal::canContinueToUse(ServerNetworkHandler &owner, MobActor &mob) {
    const MobActor *partner = _partner(owner);
    return mob.isInLove() && partner != nullptr && partner->isAlive() && partner->isInLove();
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

    mob.getLookControl().setLookAt(*partner);
    if (mLoveTime % REPATH_INTERVAL == 0)
        mob.getNavigation().moveTo(*partner, mSpeed);

    // three seconds together, then every three seconds until they touch
    ++mLoveTime;
    if (mLoveTime % BREED_TICKS == 0 && isCloseEnough(mob, *partner))
        _breed(owner, mob, *partner);
}

void BreedGoal::_breed(ServerNetworkHandler &owner, MobActor &mob, MobActor &partner) {
    std::string babyType = MobOffspring::babyTypeOf(mob, partner);
    // copies: an event can change the component groups, not the definition they point into
    const auto *breedable = mob.getBreedable();
    const auto *mate = breedable == nullptr ? nullptr : breedable->findMate(partner.getIdentifier());
    const json::Value *pregnancyEvent = mate == nullptr ? nullptr : mate->mTrigger;
    const float extraBabyChance = breedable == nullptr ? 0.0f : breedable->mExtraBabyChance;

    mob.finishBreeding(owner);
    partner.finishBreeding(owner);

    Level &level = owner.getLevelFor(mob);
    if (breedable != nullptr) {
        for (const auto &environment: breedable->mEnvironments) {
            if (hasEnvironment(level, mob.getPosition(), environment))
                continue;
            // a panda without enough bamboo around shakes its head
            owner.playLevelSound(level, CANT_BREED_SOUND, mob.getPosition(), mob.getIdentifier());
            return;
        }
    }

    // a refused baby still ends the love mode: otherwise the pair asks again every tick
    EventSignal<ActorBreedBeforeEvent> &breed = owner.getEventBus().before().mActorBreed;
    if (breed.hasSubscribers()) {
        ActorBreedBeforeEvent event(mob, partner, babyType);
        breed.emit(event);
        if (event.isCancelled())
            return;
    }

    // the callback can change pregnancy after the mate entry was selected
    const auto *currentBreedable = mob.getBreedable();
    if (currentBreedable != nullptr && currentBreedable->mCausesPregnancy) {
        _dropExperience(owner, mob);
        EntityEvents::fireTrigger(owner, mob, pregnancyEvent, &partner);
        // a sniffer has a component of its own for it
        mob.setPregnant(owner, mob.getComponent("minecraft:is_pregnant") == nullptr);
        return;
    }

    std::uniform_real_distribution<float> roll(0.0f, 1.0f);
    int32_t babies = 0;
    do {
        if (dynamic_cast<MuleActor *>(MobOffspring::create(owner, mob, partner, babyType)) != nullptr) {
            if (ServerPlayer *breeder = breederOf(owner, mob, partner))
                PlayerAchievements::award(owner, *breeder, AchievementId::ArtificialSelection);
        }
        _dropExperience(owner, mob);
    } while (++babies < MAX_BABIES && roll(breedRandom()) < extraBabyChance);
}

void BreedGoal::_dropExperience(ServerNetworkHandler &owner, MobActor &mob) {
    const int experience = mob.getBreedingExperience();
    owner.spawnExperienceOrbs(owner.getLevelFor(mob), mob.getPosition(),
                              experience >= 0 ? experience : MobActor::randomRange(MIN_EXPERIENCE, MAX_EXPERIENCE));
}
