#pragma once

#include "Core/Math/Vector3f.h"

#include <cstdint>

class Actor;
class Level;
class ServerActor;
class ServerNetworkHandler;
class ServerPlayer;
class Tag;
class EntityDataMap;

// a lead from a minecraft:leashable actor to its holder: a player, or an actor with minecraft:leashable_to;
// follows the leashed actor's presets
class ActorLeash {
public:
    bool isLeashed() const {
        return mHolderId != 0;
    }

    int64_t getHolderId() const {
        return mHolderId;
    }

    void attach(ServerNetworkHandler &owner, ServerActor &actor, int64_t holderUniqueId);

    // minecraft:leashable_to: every lead the player holds nearby moves to the holder; false when there was none
    static bool tieHeldLeads(ServerNetworkHandler &owner, ServerPlayer &player, ServerActor &holder);

    // shears cut the lead of the actor and those it holds, but for one another player holds; false when none was cut
    static bool cutLeads(ServerNetworkHandler &owner, ServerPlayer &player, ServerActor &target);

    // byHand: its holder takes the lead off, it does not break
    void detach(ServerNetworkHandler &owner, ServerActor &actor, bool dropLead, bool byHand = false);

    void tick(ServerNetworkHandler &owner, ServerActor &actor);

    void appendSpawnMetadata(EntityDataMap &metadata) const;

    void saveNbt(Tag &data) const;

    void loadNbt(const Tag &data);

private:
    enum class SpringType : uint8_t { Bouncy = 0, Dampened = 1, QuadDampened = 2 };

    struct Preset {
        float mSoftDistance;
        float mHardDistance;
        float mMaxDistance;
        SpringType mSpringType;
        float mRotationAdjustment;
    };

    Preset _preset(ServerNetworkHandler &owner, ServerActor &actor, Actor &holder) const;

    void _pull(ServerActor &actor, const Actor &holder, const Preset &preset, float distance);

    // the pull off its middle turns the actor
    void _spin(Level &level, ServerActor &actor);

    bool _canCut(ServerNetworkHandler &owner, const ServerPlayer &player, const ServerActor &actor) const;

    void _sync(ServerNetworkHandler &owner, ServerActor &actor);

    int64_t mHolderId = 0;
    // a player holder may be offline and keep the lead; an actor holder that is gone drops it, unless its
    // leashable_to keeps leads past its removal
    bool mHeldByActor = false;
    bool mKeptPastRemoval = false;
    Vector3f mPathTarget;
    // degrees a tick
    float mSpin = 0.0f;
};
