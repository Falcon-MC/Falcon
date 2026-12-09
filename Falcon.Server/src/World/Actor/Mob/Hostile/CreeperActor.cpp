#include "World/Actor/Mob/Hostile/CreeperActor.h"

#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/ActorFlags.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "Network/ServerNetworkHandler.h"

#include <algorithm>
#include <string>
#include <vector>

FALCON_REGISTER_ACTOR(CreeperActor, CreeperActor::IDENTIFIER);

namespace {
    const char *const FUSE_SOUND = "fuse";
    const char *const CHARGED_COMPONENT = "minecraft:is_charged";
    const char *const TAG_POWERED = "powered";

    struct HeadDrop {
        const char *mActor;
        const char *mHead;
    };

    const HeadDrop HEAD_DROPS[] = {{"minecraft:zombie", "minecraft:zombie_head"},
                                   {"minecraft:skeleton", "minecraft:skeleton_skull"},
                                   {"minecraft:creeper", "minecraft:creeper_head"},
                                   {"minecraft:wither_skeleton", "minecraft:wither_skeleton_skull"},
                                   {"minecraft:piglin", "minecraft:piglin_head"}};

    const char *headOf(const std::string &identifier) {
        for (const HeadDrop &drop: HEAD_DROPS) {
            if (identifier == drop.mActor)
                return drop.mHead;
        }

        return nullptr;
    }
}

void CreeperActor::tick(ServerNetworkHandler &owner) {
    HostileActor::tick(owner);

    if (!isAlive() || isDead() || isExpired())
        return;

    // the game swells the creeper by its ignited flag, which the lit fuse of minecraft:explode keeps
    const bool ignited = getFlags().get(ActorFlag::Ignited);
    mSwellDirection = ignited ? 1 : -1;
    if (ignited && mSwell == 0)
        owner.playLevelSound(owner.getLevelFor(*this), FUSE_SOUND, getPosition(), getIdentifier());
    mSwell = std::clamp(mSwell + mSwellDirection, 0, MAX_SWELL);
}

bool CreeperActor::isPowered() const {
    return mPowered || getComponent(CHARGED_COMPONENT) != nullptr;
}

void CreeperActor::detonate(ServerNetworkHandler &owner, Explosion &explosion, bool breaksBlocks) {
    std::vector<int64_t> headCandidates;
    if (isPowered()) {
        for (auto &entry: owner.getActorMap()) {
            ServerActor &actor = *entry.second;
            if (&actor != this && actor.isAlive() && headOf(actor.getTypeId()) != nullptr)
                headCandidates.push_back(entry.first);
        }
    }

    HostileActor::detonate(owner, explosion, breaksBlocks);
    _dropChargedHead(owner, headCandidates);
}

void CreeperActor::_dropChargedHead(ServerNetworkHandler &owner, const std::vector<int64_t> &candidates) {
    for (const int64_t id: candidates) {
        const auto found = owner.getActorMap().find(id);
        if (found == owner.getActorMap().end())
            continue;

        ServerActor &actor = *found->second;
        if (actor.isAlive() && !actor.isDead())
            continue;

        owner.spawnItemActor(owner.getLevelFor(actor), headOf(actor.getTypeId()), 1, actor.getPosition());
        return;
    }
}

void CreeperActor::onStruckByLightning(ServerNetworkHandler &owner) {
    if (mPowered)
        return;

    mPowered = true;
    getFlags().set(ActorFlag::Powered, true);
    owner.syncActorFlags(*this);
}

Tag CreeperActor::saveNbt() const {
    Tag data = HostileActor::saveNbt();
    data.putByte(TAG_POWERED, mPowered ? 1 : 0);
    return data;
}

void CreeperActor::loadNbt(const Tag &data) {
    HostileActor::loadNbt(data);
    mPowered = data.getByte(TAG_POWERED, 0) != 0;
    getFlags().set(ActorFlag::Powered, mPowered);
}
