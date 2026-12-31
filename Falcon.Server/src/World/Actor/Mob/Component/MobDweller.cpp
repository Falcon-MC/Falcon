#include "World/Actor/Mob/Component/MobDweller.h"

#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "World/Village/VillageManager.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <string>
#include <vector>

namespace {
    const char *const DWELLER_COMPONENT = "minecraft:dweller";
    const char *const TAG_REWARD_FIRST_FOUNDING = "RewardPlayersOnFirstFounding";
    const char *const TAG_PREFERRED_PROFESSION = "PreferredProfession";
    const float DEFAULT_BOUNDS_TOLERANCE = 10.0f;
    const int32_t MIGRATION_RADIUS = 64;
    const char *const CAN_JOIN_RAID_COMPONENT = "minecraft:can_join_raid";
    const char *const SPAWN_FOR_RAID_EVENT = "minecraft:spawn_for_raid";
    // recruits are looked for in the recruiter's box grown by 16 on every axis
    const float RECRUIT_RANGE = 16.0f;
    // standing a player loses with the village
    const int32_t HURT_ADULT_STANDING = -1;
    const int32_t HURT_CHILD_STANDING = -3;
    const int32_t KILLED_INHABITANT_STANDING = -2;
    const int32_t KILLED_DEFENDER_STANDING = -5;

    std::shared_ptr<Village> raidedVillageAt(ServerNetworkHandler &owner, const MobActor &mob) {
        // the village whose own box holds the mob, without margin
        const Vector3f &position = mob.getPosition();
        const Vector3i origin((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                              (int32_t) std::floor(position.z));
        std::shared_ptr<Village> village = owner.getLevelFor(mob).getVillageManager().getClosestVillage(origin, 0);
        return village != nullptr && village->getRaid() != nullptr ? village : nullptr;
    }

    std::mt19937 &dwellerRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    DwellerRole roleOf(const json::Value *value) {
        const std::string name = value == nullptr ? std::string() : value->string();
        if (name == "inhabitant")
            return DwellerRole::Inhabitant;
        if (name == "defender")
            return DwellerRole::Defender;
        if (name == "hostile")
            return DwellerRole::Hostile;
        if (name == "passive")
            return DwellerRole::Passive;
        return DwellerRole::None;
    }

    bool flagIn(const json::Value &component, const char *key) {
        const json::Value *value = component.get(key);
        return value != nullptr && value->boolean(false);
    }

}

void MobDweller::tick(ServerNetworkHandler &owner, MobActor &mob) {
    // the state is looked up again after every event: one can move the mob, and its state, to another registry
    mob.getDweller()._sync(mob);

    if (mob.getDweller().mComponent != nullptr && !mob.isExpired() && mob.isAlive()) {
        // the raid recruitment runs for a hostile dweller on the tick its update comes due
        if (mob.getDweller().mUpdateCountdown == 0 && mob.getDweller().mRole == DwellerRole::Hostile)
            _recruitForRaid(owner, mob);

        if (mob.getDweller().mUpdateCountdown == 0)
            _updateVillage(owner, mob);

        // the countdown set by an update is already decremented on the same tick
        MobDweller &updated = mob.getDweller();
        if (updated.mUpdateCountdown != 0)
            --updated.mUpdateCountdown;
    }

    MobDweller &dweller = mob.getDweller();
    if (dweller.mRaidJoinQueued)
        dweller._tryJoinRaid(owner, mob);
}

void MobDweller::_sync(const MobActor &mob) {
    const json::Value *component = mob.getComponent(DWELLER_COMPONENT);
    if (component == mComponent)
        return;
    mComponent = component;
    if (component != nullptr)
        _read(*component);
}

void MobDweller::onHurt(ServerNetworkHandler &owner, const MobActor &mob, const Actor *attacker) {
    const std::shared_ptr<Village> village = mVillage.lock();
    if (village == nullptr || attacker == nullptr || !attacker->isAlive()
        || (mRole != DwellerRole::Inhabitant && mRole != DwellerRole::Defender))
        return;

    village->addAggressor(attacker->getRuntimeId(), owner.getCurrentTick());
    if (mRole == DwellerRole::Inhabitant && attacker->isPlayer())
        village->changeStanding(attacker->getUniqueId(), mob.getFlags().get(ActorFlag::Baby) ? HURT_CHILD_STANDING
                                                                                             : HURT_ADULT_STANDING);
}

void MobDweller::onDeath(const MobActor &mob, const ServerPlayer *killer) {
    const std::shared_ptr<Village> village = mVillage.lock();
    if (village != nullptr) {
        Raid *raid = village->getRaid();
        if (mRole == DwellerRole::Hostile && killer != nullptr && raid != nullptr)
            raid->addHero(killer->getUniqueId());
        if (mRole == DwellerRole::Defender && killer != nullptr)
            village->changeStanding(killer->getUniqueId(), KILLED_DEFENDER_STANDING);
        if (mRole == DwellerRole::Inhabitant && killer != nullptr)
            village->changeStanding(killer->getUniqueId(), KILLED_INHABITANT_STANDING);
        village->removeDweller(mRole, mob.getUniqueId());
    }
    mVillage.reset();
}

void MobDweller::joinVillage(ServerNetworkHandler &owner, MobActor &mob, Village &village) {
    // the raid_configuration group adding the component may have come after the last tick read it
    _sync(mob);
    if (mComponent == nullptr || mRole == DwellerRole::None)
        return;

    if (mVillage.lock().get() == &village)
        return;

    _join(owner, mob, village);
}

void MobDweller::_join(ServerNetworkHandler &owner, MobActor &mob, Village &village) {
    const int64_t id = mob.getUniqueId();
    const DwellerRole role = mob.getDweller().mRole;
    if (const std::shared_ptr<Village> current = mob.getDweller().mVillage.lock())
        current->removeDweller(role, id);
    village.addDweller(owner, role, id);

    MobDweller &dweller = mob.getDweller();
    dweller.mVillage = village.shared_from_this();
    dweller.mHasJoinedVillage = true;
    dweller._onJoined(village);
}

void MobDweller::saveNbt(const MobActor &mob, Tag &data) const {
    if (mob.getComponent(DWELLER_COMPONENT) == nullptr)
        return;
    data.putByte(TAG_REWARD_FIRST_FOUNDING, mRewardsFirstFounding ? 1 : 0);
    if (!mPreferredProfession.empty())
        data.putString(TAG_PREFERRED_PROFESSION, mPreferredProfession);
}

bool MobDweller::isSavedIn(const Tag &data) {
    return data.contains(TAG_REWARD_FIRST_FOUNDING) || data.contains(TAG_PREFERRED_PROFESSION);
}

void MobDweller::loadNbt(const Tag &data) {
    mRewardsFirstFounding = data.getByte(TAG_REWARD_FIRST_FOUNDING, mRewardsFirstFounding ? 1 : 0) != 0;
    mPreferredProfession = data.getString(TAG_PREFERRED_PROFESSION, mPreferredProfession);
}

void MobDweller::_onJoined(Village &village) {
    if (mRole != DwellerRole::Inhabitant || !mRewardsFirstFounding)
        return;

    mRewardsFirstFounding = false;
    village.changeAllStandings(mFirstFoundingReward);
}

void MobDweller::_read(const json::Value &component) {
    mRole = roleOf(component.get("dweller_role"));
    mCanFindPoi = flagIn(component, "can_find_poi");
    mCanMigrate = flagIn(component, "can_migrate");
    const json::Value *base = component.get("update_interval_base");
    mUpdateIntervalBase = base == nullptr ? 0 : base->integer(0);
    const json::Value *variant = component.get("update_interval_variant");
    mUpdateIntervalVariant = variant == nullptr ? 0 : variant->integer(0);
    const json::Value *tolerance = component.get("dwelling_bounds_tolerance");
    mBoundsTolerance = tolerance == nullptr ? DEFAULT_BOUNDS_TOLERANCE
                                            : (float) tolerance->number(DEFAULT_BOUNDS_TOLERANCE);
    // kept when the villager loses its job: an unskilled one names no profession
    const json::Value *profession = component.get("preferred_profession");
    if (profession != nullptr && !profession->string().empty())
        mPreferredProfession = profession->string();
    const json::Value *reward = component.get("first_founding_reward");
    mFirstFoundingReward = reward == nullptr ? 0 : (int32_t) reward->number(0.0);
}

void MobDweller::_updateVillage(ServerNetworkHandler &owner, MobActor &mob) {
    MobDweller &dweller = mob.getDweller();
    VillageManager &villages = owner.getLevelFor(mob).getVillageManager();
    const int64_t id = mob.getUniqueId();
    if (dweller.mCanFindPoi)
        villages.requestScan(id);

    const int32_t variant = dweller.mUpdateIntervalVariant;
    const int32_t roll = variant > 0 ? std::uniform_int_distribution<int32_t>(0, variant - 1)(dwellerRandom()) : 0;
    dweller.mUpdateCountdown = dweller.mUpdateIntervalBase + roll;

    // the game saves the dweller's village with the actor; a reloaded dweller finds it again here: joining anew
    // would drop its claims without releasing them
    if (!dweller.mHasJoinedVillage) {
        dweller.mVillage = villages.getDwellerVillage(dweller.mRole, id);
        dweller.mHasJoinedVillage = !dweller.mVillage.expired();
    }

    const std::shared_ptr<Village> current = dweller.mVillage.lock();
    const Vector3f &position = mob.getPosition();
    const bool mayMove = dweller.mCanMigrate || !dweller.mHasJoinedVillage;
    if (mayMove && (current == nullptr || !current->contains(dweller.mBoundsTolerance, position))) {
        const Vector3i origin((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                              (int32_t) std::floor(position.z));
        const std::shared_ptr<Village> next = villages.getClosestVillageForDweller(origin, MIGRATION_RADIUS);
        if (next != nullptr && next != current)
            _join(owner, mob, *next);
    } else if (current != nullptr) {
        current->markDwellerSeen(dweller.mRole, id);
    }

    MobDweller &updated = mob.getDweller();
    const std::shared_ptr<Village> joined = updated.mVillage.lock();
    if (joined == nullptr || !joined->hasDweller(updated.mRole, id))
        updated.mVillage.reset();
}

void MobDweller::_recruitForRaid(ServerNetworkHandler &owner, const MobActor &mob) {
    // a raider of a village under raid, standing in that village, calls the mobs around it that can
    // join a raid and are not queued or raiding already; a won or lost raid still recruits while it celebrates
    const std::shared_ptr<Village> village = raidedVillageAt(owner, mob);
    if (village == nullptr || !village->hasDweller(DwellerRole::Hostile, mob.getUniqueId()))
        return;

    const Raid &raid = *village->getRaid();
    const AxisAlignedBB area = ActorPushSystem::boundingBoxOf(mob).expand(RECRUIT_RANGE, RECRUIT_RANGE, RECRUIT_RANGE);
    // the whole width of the area reaches any candidate whose own box overlaps it
    const float reach = std::max(area.mMaxX - area.mMinX, area.mMaxZ - area.mMinZ);
    std::vector<MobActor *> recruits;
    owner.forEachActorNear(mob.getPosition(), reach, [&](ServerActor &actor) {
        MobActor *candidate = dynamic_cast<MobActor *>(&actor);
        if (candidate == nullptr || candidate == &mob || !candidate->sharesLevelWith(mob) || candidate->isExpired()
            || !candidate->isAlive() || candidate->getComponent(CAN_JOIN_RAID_COMPONENT) == nullptr
            || candidate->getDweller().isRaidJoinQueued() || raid.hasRaider(candidate->getUniqueId())
            || !ActorPushSystem::boundingBoxOf(*candidate).intersectsWith(area))
            return;
        recruits.push_back(candidate);
    });

    for (MobActor *recruit: recruits) {
        recruit->fireEvent(owner, SPAWN_FOR_RAID_EVENT);
        recruit->getDweller().queueRaidJoin();
    }
}

void MobDweller::_tryJoinRaid(ServerNetworkHandler &owner, const MobActor &mob) {
    // the recruit stays queued until it is a hostile dweller of the raided village it stands in, even
    // after that raid ends; only a successful join drops the request
    if (mob.isExpired())
        return;

    const std::shared_ptr<Village> village = raidedVillageAt(owner, mob);
    if (village == nullptr || !village->hasDweller(DwellerRole::Hostile, mob.getUniqueId()))
        return;

    village->getRaid()->addRecruit(mob.getUniqueId(), mob.getHealth());
    mRaidJoinQueued = false;
}
