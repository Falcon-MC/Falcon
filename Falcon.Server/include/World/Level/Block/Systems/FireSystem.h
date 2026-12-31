#pragma once

#include "Core/Math/Vector3i.h"

#include <cstdint>
#include <string>

class BlockState;
class Level;
class ServerActor;
class ServerNetworkHandler;
class ServerPlayer;

// spread gated by the dofiretick game rule
class FireSystem {
public:
    static constexpr int MAX_AGE = 15;
    static constexpr int TICK_RATE = 30;
    static constexpr int COMBUST_TICKS = 160;
    static constexpr float CONTACT_DAMAGE = 1.0f;
    static constexpr int UNBURNABLE = -1;

    static bool matches(const std::string &identifier);

    static int getBurnChance(const std::string &identifier);

    static int getBurnAbility(const std::string &identifier);

    static bool canBeIgnitedAgainst(const std::string &identifier);

    static bool canSurviveAt(Level &level, const Vector3i &position);

    // igniter: the player lighting it, null when none; scripts learn who activated a portal
    static bool ignite(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                       bool canLightPortal = false, ServerPlayer *igniter = nullptr);

    static void igniteFromLightning(ServerNetworkHandler &owner, Level &level, const Vector3i &strike);

    static void onNormalUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state);

    static void onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                  const BlockState &state);

    // an actor whose box crosses fire; players burn as they move
    static void touchActor(ServerNetworkHandler &owner, ServerActor &actor, const Vector3i &position, float damage);

    static void scheduleUpdate(Level &level, const Vector3i &position, int64_t delay);

    static void tick(ServerNetworkHandler &owner, Level &level);

    static void forgetLevel(const Level &level);
};
