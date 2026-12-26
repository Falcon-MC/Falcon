#include "Network/Handler/InteractionSight.h"

#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockClip.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/ShownBlocks.h"
#include "World/Level/Level.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

namespace {
    // standing, sneaking and crawling: the client may have changed pose since its last input
    const float EYE_HEIGHTS[] = {1.62f, 1.27f, 0.4f};
    // to the sides, for the way made since then; within the player's box, so never past the wall it leans on
    const float SIDE_STEP = 0.25f;
    const float THIRD_PERSON_DISTANCE = 4.0f;
    const float CAMERA_MARGIN = 0.1f;
    // the points looked at on a face: its middle, and near its corners
    const float CORNER_INSET = 0.1f;
    const float FACE_DEPTH = 0.001f;

    std::vector<Vector3f> eyesOf(Level &level, const ServerPlayer &player) {
        const Vector3f &feet = player.getPosition();
        const float scale = player.getScale();
        std::vector<Vector3f> eyes;
        for (const float height: EYE_HEIGHTS)
            eyes.emplace_back(feet.x, feet.y + height * scale, feet.z);

        const Vector3f eye = eyes.front();
        const float side = SIDE_STEP * scale;
        eyes.emplace_back(eye.x + side, eye.y, eye.z);
        eyes.emplace_back(eye.x - side, eye.y, eye.z);
        eyes.emplace_back(eye.x, eye.y, eye.z + side);
        eyes.emplace_back(eye.x, eye.y, eye.z - side);

        // the camera behind the player, which blocks push forward
        const Vector3f look = player.getLookDirection();
        const auto behind = [&](float distance) {
            return Vector3f(eye.x - look.x * distance, eye.y - look.y * distance, eye.z - look.z * distance);
        };
        float distance = THIRD_PERSON_DISTANCE * scale;
        BlockClipHit hit;
        if (BlockClip::clip(level, eye, behind(distance), nullptr, hit)) {
            const Vector3f gap(hit.mPosition.x - eye.x, hit.mPosition.y - eye.y, hit.mPosition.z - eye.z);
            distance = std::sqrt(gap.x * gap.x + gap.y * gap.y + gap.z * gap.z) - CAMERA_MARGIN;
        }
        if (distance > 0.0f)
            eyes.push_back(behind(distance));
        return eyes;
    }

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

    bool sees(Level &level, const ServerPlayer &player, const AxisAlignedBB &box, const Vector3i *target,
              const std::optional<Vector3f> &clicked) {
        const auto reaches = [&](const Vector3f &from, const Vector3f &to) {
            BlockClipHit hit;
            if (!BlockClip::clip(level, from, to, nullptr, hit, false, true))
                return true;
            // a plugin may show this player something else there
            return (target != nullptr && hit.mBlock == *target)
                   || player.getShownBlocks().find(hit.mBlock.x, hit.mBlock.y, hit.mBlock.z) != nullptr;
        };
        const std::vector<Vector3f> eyes = eyesOf(level, player);
        if (clicked.has_value()) {
            for (const Vector3f &eye: eyes) {
                if (reaches(eye, *clicked))
                    return true;
            }
        }
        for (const Vector3f &eye: eyes) {
            const std::vector<Vector3f> points = pointsFacing(box, eye);
            if (points.empty())
                return true;
            for (const Vector3f &point: points) {
                if (reaches(eye, point))
                    return true;
            }
        }
        return false;
    }
}

bool InteractionSight::seesBlock(Level &level, const ServerPlayer &player, const Vector3i &position,
                                 const BlockState &state, const Vector3f &clickPosition) {
    AxisAlignedBB box = BlockShape::getShapeAt(state, position.x, position.y, position.z);
    if (box.isEmpty())
        box = AxisAlignedBB((float) position.x, (float) position.y, (float) position.z, (float) position.x + 1.0f,
                            (float) position.y + 1.0f, (float) position.z + 1.0f);
    // kept in the block: the client names any point it wants
    const Vector3f clicked((float) position.x + std::clamp(clickPosition.x, FACE_DEPTH, 1.0f - FACE_DEPTH),
                           (float) position.y + std::clamp(clickPosition.y, FACE_DEPTH, 1.0f - FACE_DEPTH),
                           (float) position.z + std::clamp(clickPosition.z, FACE_DEPTH, 1.0f - FACE_DEPTH));
    return sees(level, player, box, &position, clicked);
}

bool InteractionSight::seesBox(Level &level, const ServerPlayer &player, const AxisAlignedBB &box) {
    return sees(level, player, box, nullptr, std::nullopt);
}
