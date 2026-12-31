#pragma once

#include "Core/Json/Json.h"
#include "Core/NBT/Tag.h"
#include "World/Village/Village.h"

#include <cstdint>
#include <memory>

class Actor;
class MobActor;
class ServerNetworkHandler;
class ServerPlayer;

// minecraft:dweller: requests poi scans, keeps the mob registered with its village
class MobDweller {
public:
    static void tick(ServerNetworkHandler &owner, MobActor &mob);

    // an inhabitant or a defender hit by something makes it an aggressor of the village; a player hitting an
    // inhabitant loses standing
    void onHurt(ServerNetworkHandler &owner, const MobActor &mob, const Actor *attacker);

    // releases everything the dweller claimed; killing a hostile dweller of a raided village makes the killer a hero
    void onDeath(const MobActor &mob, const ServerPlayer *killer);

    // raiders are bound to the village they raid; no-op without the component
    void joinVillage(ServerNetworkHandler &owner, MobActor &mob, Village &village);

    // joins once it is a hostile dweller of a raided village
    void queueRaidJoin() {
        mRaidJoinQueued = true;
    }

    bool isRaidJoinQueued() const {
        return mRaidJoinQueued;
    }

    bool isActive() const {
        return mComponent != nullptr;
    }

    DwellerRole getRole() const {
        return mRole;
    }

    // the profession a villager works in or last worked in, empty for one that never had any
    const std::string &getPreferredProfession() const {
        return mPreferredProfession;
    }

    std::shared_ptr<Village> getVillage() const {
        return mVillage.lock();
    }

    // only for a mob with the component, as the game saves it
    void saveNbt(const MobActor &mob, Tag &data) const;

    static bool isSavedIn(const Tag &data);

    void loadNbt(const Tag &data);

private:
    void _read(const json::Value &component);

    void _sync(const MobActor &mob);

    static void _updateVillage(ServerNetworkHandler &owner, MobActor &mob);

    // leaves the village it was in; a claim there runs the mob's events
    static void _join(ServerNetworkHandler &owner, MobActor &mob, Village &village);

    static void _recruitForRaid(ServerNetworkHandler &owner, const MobActor &mob);

    void _tryJoinRaid(ServerNetworkHandler &owner, const MobActor &mob);

    // an inhabitant joining its first village raises every player the village knows by first_founding_reward
    void _onJoined(Village &village);

    const json::Value *mComponent = nullptr;
    DwellerRole mRole = DwellerRole::None;
    std::string mPreferredProfession;
    bool mCanFindPoi = false;
    bool mCanMigrate = false;
    bool mHasJoinedVillage = false;
    bool mRaidJoinQueued = false;
    bool mRewardsFirstFounding = true;
    int32_t mFirstFoundingReward = 0;
    int64_t mUpdateIntervalBase = 0;
    int32_t mUpdateIntervalVariant = 0;
    float mBoundsTolerance = 0.0f;
    int64_t mUpdateCountdown = 0;
    std::weak_ptr<Village> mVillage;
};
