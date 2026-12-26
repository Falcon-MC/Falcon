#include "Network/Handler/InteractionSight.h"

#include "Protocol/Packets/PlayerAuthInputPacket.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {
    const float EYE_HEIGHT = 1.62f;
    // the eyes of the lowest pose, crawling: the one point sure to be out of the blocks, whatever the pose
    const float BODY_HEIGHT = 0.4f;
    // above it, the eyes standing and sneaking, new and old: the pose the server knows may be late
    const float HIGHER_EYES[] = {EYE_HEIGHT - BODY_HEIGHT, 1.095f, 0.87f};
    // to the sides: within the player's box, so never past the wall it leans on
    const float SIDE_STEP = 0.25f;
    const float THIRD_PERSON_DISTANCE = 4.0f;
    const float CAMERA_MARGIN = 0.1f;
    // the way a client can be ahead of its last input received
    const float MAX_AHEAD = 3.0f;
    const size_t MAX_AHEAD_INPUTS = 40;
    // the points looked at on a face: its middle, and near its corners
    const float CORNER_INSET = 0.1f;
    const float FACE_DEPTH = 0.001f;
    // a client shows an actor where it was a few ticks ago, and points at it a little around its box
    const float ACTOR_DELAY_TICKS = 4.0f;
    const float ACTOR_MARGIN = 0.3f;

    Vector3f along(const Vector3f &from, const Vector3f &direction, float distance) {
        return Vector3f(from.x + direction.x * distance, from.y + direction.y * distance,
                        from.z + direction.z * distance);
    }

    float distanceBetween(const Vector3f &from, const Vector3f &to) {
        const float x = to.x - from.x, y = to.y - from.y, z = to.z - from.z;
        return std::sqrt(x * x + y * y + z * z);
    }

    // target: the block looked at, which hides nothing of itself; may be null
    class Sight {
    public:
        Sight(Level &level, const ServerPlayer &player, const Vector3i *target)
                : mLevel(level), mPlayer(player), mTarget(target) {}

        bool isClear(const Vector3f &from, const Vector3f &to) const {
            BlockClipHit hit;
            if (!BlockClip::clip(mLevel, from, to, nullptr, hit, false, true))
                return true;
            // a plugin may show this player something else there
            return (mTarget != nullptr && hit.mBlock == *mTarget)
                   || mPlayer.getShownBlocks().find(hit.mBlock.x, hit.mBlock.y, hit.mBlock.z) != nullptr;
        }

        // each in reach of another without crossing a block: none is past a wall
        std::vector<Vector3f> eyes(const Vector3f &clientPosition) const {
            const float scale = mPlayer.getScale();
            const Vector3f &feet = mPlayer.getPosition();
            const Vector3f known(feet.x, feet.y + BODY_HEIGHT * scale, feet.z);
            const auto bodyAt = [scale](const Vector3f &position) {
                return Vector3f(position.x, position.y - (EYE_HEIGHT - BODY_HEIGHT) * scale, position.z);
            };
            std::vector<Vector3f> eyes;

            // a click is answered at once while the moves before it wait for their tick: the client is ahead
            Vector3f latest = known;
            size_t followed = 0;
            for (const auto &input: mPlayer.getMovementInputs().getPending()) {
                const Vector3f next = bodyAt(input->mPosition);
                if (++followed > MAX_AHEAD_INPUTS || !isClear(latest, next))
                    break;
                latest = next;
            }
            const Vector3f client = bodyAt(clientPosition);
            if (std::isfinite(client.x) && std::isfinite(client.y) && std::isfinite(client.z)
                && distanceBetween(latest, client) <= MAX_AHEAD && isClear(latest, client))
                latest = client;
            const Vector3f eye = _appendPoses(eyes, latest, scale);
            _appendPoses(eyes, known, scale);

            const float side = SIDE_STEP * scale;
            for (const Vector3f &step: {Vector3f(side, 0.0f, 0.0f), Vector3f(-side, 0.0f, 0.0f),
                                        Vector3f(0.0f, 0.0f, side), Vector3f(0.0f, 0.0f, -side)}) {
                const Vector3f beside = along(eye, step, 1.0f);
                if (isClear(eye, beside))
                    eyes.push_back(beside);
            }

            // the cameras behind and in front of the player, which blocks push back
            const Vector3f look = mPlayer.getLookDirection();
            for (const float way: {-1.0f, 1.0f}) {
                float distance = THIRD_PERSON_DISTANCE * scale;
                BlockClipHit hit;
                if (BlockClip::clip(mLevel, eye, along(eye, look, way * distance), nullptr, hit))
                    distance = distanceBetween(eye, hit.mPosition) - CAMERA_MARGIN;
                if (distance > 0.0f)
                    eyes.push_back(along(eye, look, way * distance));
            }
            return eyes;
        }

    private:
        // the eyes of each pose that fits there; the highest of them is returned
        Vector3f _appendPoses(std::vector<Vector3f> &eyes, const Vector3f &body, float scale) const {
            const size_t first = eyes.size();
            for (const float higher: HIGHER_EYES) {
                const Vector3f eye(body.x, body.y + higher * scale, body.z);
                if (isClear(body, eye))
                    eyes.push_back(eye);
            }
            eyes.push_back(body);
            return eyes[first];
        }

        Level &mLevel;
        const ServerPlayer &mPlayer;
        const Vector3i *mTarget;
    };

    // on each face of the box turned to the eye; none from inside the box
    std::vector<Vector3f> pointsFacing(const AxisAlignedBB &box, const Vector3f &eye) {
        const float low[3] = {box.mMinX, box.mMinY, box.mMinZ};
        const float high[3] = {box.mMaxX, box.mMaxY, box.mMaxZ};
        const float from[3] = {eye.x, eye.y, eye.z};
        static const float SPOTS[5][2] = {{0.5f, 0.5f},
                                          {CORNER_INSET, CORNER_INSET},
                                          {CORNER_INSET, 1.0f - CORNER_INSET},
                                          {1.0f - CORNER_INSET, CORNER_INSET},
                                          {1.0f - CORNER_INSET, 1.0f - CORNER_INSET}};
        std::vector<Vector3f> points;
        for (int axis = 0; axis < 3; ++axis) {
            if (from[axis] >= low[axis] && from[axis] <= high[axis])
                continue;
            const int first = (axis + 1) % 3;
            const int second = (axis + 2) % 3;
            for (const auto &spot: SPOTS) {
                float point[3];
                point[axis] = from[axis] < low[axis] ? low[axis] + FACE_DEPTH : high[axis] - FACE_DEPTH;
                point[first] = low[first] + (high[first] - low[first]) * spot[0];
                point[second] = low[second] + (high[second] - low[second]) * spot[1];
                points.emplace_back(point[0], point[1], point[2]);
            }
        }
        return points;
    }

    // clicked: where the client says it pointed, looked at first: from its own eyes, that is its very crosshair
    bool sees(const Sight &sight, const std::vector<Vector3f> &eyes, const std::vector<Vector3f> &clicked,
              const std::vector<AxisAlignedBB> &boxes) {
        for (const Vector3f &point: clicked) {
            for (const Vector3f &eye: eyes) {
                if (sight.isClear(eye, point))
                    return true;
            }
        }
        for (const AxisAlignedBB &box: boxes) {
            for (const Vector3f &eye: eyes) {
                const std::vector<Vector3f> points = pointsFacing(box, eye);
                if (points.empty())
                    return true;
                for (const Vector3f &point: points) {
                    if (sight.isClear(eye, point))
                        return true;
                }
            }
        }
        return false;
    }

    // under a camera a script or a command placed, the client points from there
    bool hasPlacedCamera(const ServerPlayer &player) {
        const std::string &preset = player.getCameraState().mPreset;
        return !preset.empty() && preset != "minecraft:first_person" && preset != "minecraft:third_person"
               && preset != "minecraft:third_person_front";
    }

    bool isInside(const AxisAlignedBB &box, const Vector3f &point) {
        return point.x >= box.mMinX && point.x <= box.mMaxX && point.y >= box.mMinY && point.y <= box.mMaxY
               && point.z >= box.mMinZ && point.z <= box.mMaxZ;
    }
}

bool InteractionSight::isContainer(const BlockState &state) {
    const Block *block = VanillaBlocks::fromIdentifier(state.mName);
    return block == nullptr || block->getBlockActorId() != nullptr
           || BlockIdentifier::equalsAny(state.mName, {"minecraft:crafting_table", "minecraft:anvil",
                                                       "minecraft:chipped_anvil", "minecraft:damaged_anvil",
                                                       "minecraft:stonecutter_block", "minecraft:cartography_table",
                                                       "minecraft:smithing_table", "minecraft:grindstone",
                                                       "minecraft:loom"});
}

bool InteractionSight::seesBlock(Level &level, const ServerPlayer &player, const Vector3i &position,
                                 const BlockState &state, const Vector3f &clientPosition,
                                 const Vector3f &clickPosition) {
    if (hasPlacedCamera(player))
        return true;

    AxisAlignedBB box = BlockShape::getShapeAt(state, position.x, position.y, position.z);
    if (box.isEmpty())
        box = AxisAlignedBB((float) position.x, (float) position.y, (float) position.z, (float) position.x + 1.0f,
                            (float) position.y + 1.0f, (float) position.z + 1.0f);
    // kept in the block: the client names any point it wants
    const Vector3f clicked((float) position.x + std::clamp(clickPosition.x, FACE_DEPTH, 1.0f - FACE_DEPTH),
                           (float) position.y + std::clamp(clickPosition.y, FACE_DEPTH, 1.0f - FACE_DEPTH),
                           (float) position.z + std::clamp(clickPosition.z, FACE_DEPTH, 1.0f - FACE_DEPTH));
    const Sight sight(level, player, &position);
    return sees(sight, sight.eyes(clientPosition), {clicked}, {box});
}

bool InteractionSight::seesActor(Level &level, const ServerPlayer &player, const ServerActor &actor,
                                 const Vector3f &clientPosition, const Vector3f &clickPosition) {
    if (hasPlacedCamera(player))
        return true;

    const AxisAlignedBB box = ActorPushSystem::shownBoxOf(actor);
    const Vector3f motion = actor.getMotion();
    const AxisAlignedBB late = box.offset(-motion.x * ACTOR_DELAY_TICKS, -motion.y * ACTOR_DELAY_TICKS,
                                          -motion.z * ACTOR_DELAY_TICKS);
    std::vector<Vector3f> clicked;
    if (std::isfinite(clickPosition.x) && std::isfinite(clickPosition.y) && std::isfinite(clickPosition.z)
        && (isInside(box.expand(ACTOR_MARGIN, ACTOR_MARGIN, ACTOR_MARGIN), clickPosition)
            || isInside(late.expand(ACTOR_MARGIN, ACTOR_MARGIN, ACTOR_MARGIN), clickPosition)))
        clicked.push_back(clickPosition);
    const Sight sight(level, player, nullptr);
    return sees(sight, sight.eyes(clientPosition), clicked, {box, late});
}
