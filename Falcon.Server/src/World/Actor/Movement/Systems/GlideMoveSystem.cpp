#include "World/Actor/Movement/Systems/GlideMoveSystem.h"
#include <algorithm>
#include <cmath>
#include "Protocol/Packets/MovementEffectPacket.h"
#include "World/Actor/Component/FallFlyTicksComponent.h"
#include "World/Actor/Movement/PlayerMovementContext.h"
#include "World/Actor/Player/ServerPlayer.h"

using namespace MovementPhysics;

namespace {
    constexpr float ROCKET_SPEED = 1.5f;
    constexpr float CREATIVE_LIFT = 0.1f;
    // inputs into the glide, from then on the jump key lifts a creative player; it stops the glide of the others
    constexpr int32_t CREATIVE_LIFT_DELAY = 10;
}

namespace MovementPhysics {
    // GlideMoveSystem, before collision resolution
    void glide(Vector3f &velocity, const PlayerAuthInputPacket &packet, bool slowFalling, bool boosted) {
        const float pitch = packet.mRotation.x * MOJANG_PI / 180.0f;
        const float yaw = packet.mRotation.y * MOJANG_PI / 180.0f;
        const float cosine = mojangCos(pitch);
        const Vector3f look(-mojangSin(yaw) * cosine, -mojangSin(pitch), mojangCos(yaw) * cosine);
        const float horizontalLook = std::sqrt(look.x * look.x + look.z * look.z);
        const float horizontalSpeed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
        const float lift = std::min(std::sqrt(look.x * look.x + look.y * look.y + look.z * look.z) * 2.5f, 1.0f)
                           * cosine * cosine;
        velocity.y -= (slowFalling ? -0.0075f : -0.06f) * lift - (slowFalling ? -0.01f : -0.08f);
        if (velocity.y < 0.0f && horizontalLook > 0.0f) {
            const float fallLift = velocity.y * -0.1f * lift;
            velocity.x += fallLift * look.x * (1.0f / horizontalLook);
            velocity.y += fallLift;
            velocity.z += fallLift * look.z * (1.0f / horizontalLook);
        }
        if (pitch < 0.0f && horizontalLook > 0.0f) {
            const float climb = horizontalSpeed * mojangSin(pitch) * -0.04f;
            velocity.x -= climb * look.x * (1.0f / horizontalLook);
            velocity.y += climb * 3.2f;
            velocity.z -= climb * look.z * (1.0f / horizontalLook);
        }
        if (horizontalLook > 0.0f) {
            velocity.x += (look.x * (1.0f / horizontalLook) * horizontalSpeed - velocity.x) * 0.1f;
            velocity.z += (look.z * (1.0f / horizontalLook) * horizontalSpeed - velocity.z) * 0.1f;
        }
        if (boosted) {
            velocity.x += (look.x * ROCKET_SPEED - velocity.x) * 0.5f + look.x * 0.1f;
            velocity.y += (look.y * ROCKET_SPEED - velocity.y) * 0.5f + look.y * 0.1f;
            velocity.z += (look.z * ROCKET_SPEED - velocity.z) * 0.5f + look.z * 0.1f;
        }
        velocity.x *= 0.99f;
        velocity.y *= 0.98f;
        velocity.z *= 0.99f;
    }
}

void GlideMoveSystem::tick(PlayerMovementContext &context) {
    auto &state = context.state;
    auto &input = context.input;
    FallFlyTicksComponent &flight = context.player.getFallFlyTicks();

    if (!context.abilities.gliding) {
        flight.mTicks = 0;
        return;
    }

    const PlayerAuthInputPacket &packet = input.getPacket();
    if (flight.mTicks > CREATIVE_LIFT_DELAY && context.player.isCreative()
        && packet.hasInputFlag((int32_t) PlayerAuthInputData::Jumping))
        state.velocity.y += CREATIVE_LIFT;
    ++flight.mTicks;

    if (!context.waterTravel.active && !context.liquidTravel.lava)
        glide(state.velocity, packet, context.player.hasEffect(MobEffectId::SlowFalling),
              context.player.hasMovementEffect(MovementEffectType::GlideBoost, packet.mTick));
}
