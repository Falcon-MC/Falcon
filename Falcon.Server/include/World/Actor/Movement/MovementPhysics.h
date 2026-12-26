#pragma once

#include "World/Actor/Movement/MovementConstants.h"
#include "Core/Math/AxisAlignedBB.h"
#include "Core/Math/Vector3f.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "World/Level/Block/BlockView.h"

class Actor;
class Block;
class BlockBehavior;
class Level;
class ItemStack;

namespace MovementPhysics {
    float mojangSin(float radians);

    float mojangCos(float radians);

    float mojangSinDegrees(float degrees);

    float mojangCosDegrees(float degrees);

    bool input(const PlayerAuthInputPacket &packet, PlayerAuthInputData flag);

    bool activeState(bool previous, const PlayerAuthInputPacket &packet, PlayerAuthInputData start,
                     PlayerAuthInputData stop);

    bool chunkLoaded(Level &level, const Vector3f &position);

    bool collides(const BlockView &blocks, const AxisAlignedBB &box, const Actor *actor = nullptr);

    AxisAlignedBB boxAt(const Vector3f &feet, float height, float width = PLAYER_WIDTH);

    const Block *blockAt(const BlockView &blocks, float x, float y, float z);

    // how much a step on it slips, the default over nothing
    float blockFriction(const Block *ground);

    // webs, bushes and powder snow the box is in: what they leave of the velocity
    bool stuckMultiplier(const BlockView &blocks, const Actor &actor, const AxisAlignedBB &box, Vector3f &multiplier);

    // that of air where nothing is loaded
    const BlockBehavior &behaviorAt(const BlockView &blocks, int32_t x, int32_t y, int32_t z);

    // what a fall leaves once it hits the block
    float landingVelocity(const BlockBehavior &under, float velocityY);

    // a sneaking step, cut short of the edge it would fall from
    void avoidEdge(const BlockView &blocks, const Actor &actor, const AxisAlignedBB &box, Vector3f &velocity);

    // honey in or under the feet shortens a jump
    float jumpFactor(const BlockView &blocks, const Vector3f &feet);

    // what soul speed boots add to the movement attribute over that block
    float soulSpeedBonus(const ItemStack &boots, const Block &under);

    void moveRelative(Vector3f &velocity, float sideways, float forward, float speed, float yawDegrees);

}
