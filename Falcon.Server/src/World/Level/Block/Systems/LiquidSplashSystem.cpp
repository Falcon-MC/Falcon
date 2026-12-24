#include "World/Level/Block/Systems/LiquidSplashSystem.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/Component/ActorKindComponents.h"
#include "World/Actor/Component/LiquidFlagComponents.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/Systems/LiquidBlocksFetch.h"
#include "World/Level/Level.h"
#include "World/Level/Vibration/GameEvent.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
    const float LOUDNESS = 0.2f;
    // a mount under a player is heard from further
    const float RIDDEN_LOUDNESS = 0.9f;
    const float SIDEWAYS_SHARE = 0.2f;
    // the volume travels in the extra data of the sound
    const float FULL_VOLUME = 16777215.0f;

    // returns the flag as it was
    template <typename Flag>
    bool exchangeFlag(entt::handle entity, bool value) {
        const bool before = entity.all_of<Flag>();
        if (value && !before)
            entity.emplace<Flag>();
        else if (before && !value)
            entity.remove<Flag>();
        return before;
    }

    bool ridesBoat(ServerNetworkHandler &owner, const Actor &actor) {
        const Actor *vehicle = RideSystem::resolve(owner, actor.getVehicleId());
        return vehicle != nullptr && vehicle->hasKind<BoatFlagComponent>();
    }

    bool carriesPlayer(ServerNetworkHandler &owner, const Actor &actor) {
        const std::vector<int64_t> &passengers = actor.getPassengers();
        return std::any_of(passengers.begin(), passengers.end(), [&](int64_t id) {
            const Actor *passenger = RideSystem::resolve(owner, id);
            return passenger != nullptr && passenger->isPlayer();
        });
    }

    float splashVolume(ServerNetworkHandler &owner, const Actor &actor) {
        const Vector3f motion = actor.getMotion();
        const float speed = std::sqrt(motion.x * motion.x * SIDEWAYS_SHARE + motion.y * motion.y
                                      + motion.z * motion.z * SIDEWAYS_SHARE);
        return std::min(1.0f, speed * (carriesPlayer(owner, actor) ? RIDDEN_LOUDNESS : LOUDNESS));
    }
}

void LiquidSplashSystem::tick(ServerNetworkHandler &owner, Actor &actor, const LiquidContact &contact, float height) {
    const entt::handle entity = actor.getLevelEntity();
    if (!entity)
        return;

    const bool riding = actor.isRiding();
    // in both, the lava counts
    const bool inWater = contact.water && !contact.lava && !(riding && ridesBoat(owner, actor));
    const bool entersWater = !exchangeFlag<WasInWaterFlagComponent>(entity, inWater) && inWater;
    const bool entersLava = !exchangeFlag<WasInLavaFlagComponent>(entity, contact.lava) && contact.lava;

    Level &level = owner.getLevelFor(actor);
    Vector3f center = actor.getPosition();
    center.y += height * 0.5f;

    // a head that goes under or comes up takes the place of the splash; on a mob it is silent
    if (actor.isPlayer()) {
        const bool headInWater = contact.water && contact.eyeSubmerged;
        const bool headWasInWater = exchangeFlag<ActorHeadWasInWaterFlagComponent>(entity, headInWater);
        if (static_cast<const ServerPlayer &>(actor).isSpectator())
            return;
        if (!riding && headInWater != headWasInWater) {
            owner.playLevelSound(level,
                                 headInWater ? LevelSoundEvent::UNDERWATER_ENTER : LevelSoundEvent::UNDERWATER_EXIT,
                                 center, actor.getIdentifier());
            return;
        }
    } else if (entersWater && !riding && static_cast<const MobActor &>(actor).isHeadInWater(level)) {
        return;
    }

    if (entersWater)
        owner.playLevelSound(level, LevelSoundEvent::SPLASH, center, actor.getIdentifier(),
                             (int32_t) (splashVolume(owner, actor) * FULL_VOLUME));
    if (entersWater || (entersLava && !riding))
        level.postGameEvent(GameEvents::SPLASH, center, &actor);
}
