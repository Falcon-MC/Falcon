#include "World/Actor/AI/Navigation/DoorAnnotations.h"

#include "Core/Event/Event.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/AI/Navigation/PathOptions.h"
#include "World/Actor/AI/Navigation/PathTerrain.h"
#include "World/Actor/Component/BreakDoorAnnotationComponent.h"
#include "World/Actor/Component/OpenDoorAnnotationComponent.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/ActorPushSystem.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/DoorBlock.h"
#include "World/Level/Block/DoorOrientationBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <cmath>
#include <vector>

namespace {
    const float BLOCK_CENTER = 0.5f;
    const float DOOR_PANEL_LIMIT = 0.5f;
    // measured flat, from the middle of the door
    const float OPEN_REACH_SQUARED = 1.0f;
    const float PASSED_DISTANCE_SQUARED = 1.5f * 1.5f;
    // one tick in that many knocks on the door it breaks, or goes back to a door it left
    const int KNOCK_CHANCE = 20;
    const int RESUME_CHANCE = 7;

    // the sides of a block, in the order a door's direction counts them
    enum Side : int32_t { North = 0, East = 1, South = 2, West = 3 };

    int32_t sideOf(const AxisAlignedBB &panel, const Vector3i &block) {
        if (panel.mMaxX - panel.mMinX < DOOR_PANEL_LIMIT)
            return panel.mMinX - (float) block.x < DOOR_PANEL_LIMIT ? West : East;
        return panel.mMinZ - (float) block.z < DOOR_PANEL_LIMIT ? North : South;
    }

    int32_t sideTowards(const Vector3f &from, const Vector3f &to) {
        const float dx = to.x - from.x;
        const float dz = to.z - from.z;
        if (std::fabs(dx) > std::fabs(dz))
            return dx > 0.0f ? East : West;
        return dz > 0.0f ? South : North;
    }

    bool isInCell(const MobActor &mob, const Vector3i &block) {
        const AxisAlignedBB cell((float) block.x, (float) block.y, (float) block.z, (float) block.x + 1.0f,
                                 (float) block.y + 1.0f, (float) block.z + 1.0f);
        return cell.intersectsWith(ActorPushSystem::boundingBoxOf(mob), 0.0f);
    }

    Vector3f centerOf(const Vector3i &block) {
        return Vector3f((float) block.x + BLOCK_CENTER, (float) block.y + BLOCK_CENTER, (float) block.z + BLOCK_CENTER);
    }

    float flatDistanceSquared(const MobActor &mob, const Vector3i &block) {
        const Vector3f &position = mob.getPosition();
        const Vector3f center = centerOf(block);
        const float dx = position.x - center.x;
        const float dz = position.z - center.z;
        return dx * dx + dz * dz;
    }

    void setBreaking(ServerNetworkHandler &owner, MobActor &mob, bool breaking) {
        mob.getFlags().set(ActorFlag::BreakingObstruction, breaking);
        owner.syncActorFlags(mob);
    }
}

bool DoorAnnotations::isDoor(const BlockState &state) {
    return dynamic_cast<const DoorOrientationBlock *>(VanillaBlocks::fromState(state)) != nullptr;
}

bool DoorAnnotations::blocksWay(Level &level, const MobActor &mob, const Vector3i &door, const BlockState &state,
                                const Vector3f &point, const Vector3f &next) {
    std::vector<AxisAlignedBB> panels;
    BlockShape::appendShapesAt(state, door.x, door.y, door.z, &mob,
                               [&level](int32_t x, int32_t y, int32_t z) { return level.peekBlockPtr(x, y, z); },
                               panels);
    if (panels.empty())
        return false;

    const int32_t panel = sideOf(panels.front(), door);
    const int32_t way = sideTowards(point, next);
    if (panel == way)
        return true;
    // the panel is where the mob comes in: behind it once it stands in the door's block
    return ((panel + 2) & 3) == way && !isInCell(mob, door);
}

bool DoorAnnotations::canBreak(ServerNetworkHandler &owner, Level &level, const PathOptions &options,
                               const BlockState &state) {
    return (int32_t) owner.getProperties().getDifficulty() >= options.mBreakDoorDifficulty
           && level.getGameRules().getBool("mobgriefing") && (!isDoor(state) || DoorBlock::isOpenableByHand(state.mName));
}

void DoorAnnotations::tick(ServerNetworkHandler &owner, MobActor &mob) {
    _tickOpen(owner, mob);
    _tickBreak(owner, mob);
}

void DoorAnnotations::_tickOpen(ServerNetworkHandler &owner, MobActor &mob) {
    const PathOptions &options = mob.getNavigation().getOptions();
    const entt::handle entity = mob._entity();
    auto *state = entity.try_get<OpenDoorAnnotationComponent>();
    const Path &path = mob.getNavigation().getFollowedPath();
    if (!options.mOpensDoors || path.isDone()) {
        if (state != nullptr) {
            _swingBack(owner, mob, *state);
            entity.remove<OpenDoorAnnotationComponent>();
        }
        return;
    }
    if (state != nullptr && !state->mDoors.empty()
        && flatDistanceSquared(mob, state->mDoors.front()) > PASSED_DISTANCE_SQUARED)
        _swingBack(owner, mob, *state);

    Level &level = owner.getLevelFor(mob);
    const Vector3i block = PathTerrain::blockOfPoint(path.current(), mob.getSize().mWidth);
    const BlockState *found = level.peekBlockPtr(block.x, block.y, block.z);
    if (found == nullptr || !isDoor(*found) || !options.mCanPassDoors
        || flatDistanceSquared(mob, block) >= OPEN_REACH_SQUARED)
        return;
    if (DoorBlock::isOpenableByHand(found->mName) ? !options.mCanOpenDoors : !options.mCanOpenIronDoors)
        return;

    const BlockState door = *found;
    const size_t point = path.getIndex();
    if (point + 1 < path.size() && blocksWay(level, mob, block, door, path.at(point), path.at(point + 1)))
        DoorBlock::toggle(owner, level, block, door, &mob);
    // one already open counts too: the game swings it shut behind the mob
    if (state == nullptr)
        state = &entity.emplace<OpenDoorAnnotationComponent>();
    if (state->mDoors.empty() || state->mDoors.back() != block)
        state->mDoors.push_back(block);
}

void DoorAnnotations::_swingBack(ServerNetworkHandler &owner, MobActor &mob, OpenDoorAnnotationComponent &state) {
    if (state.mDoors.empty())
        return;
    const Vector3i block = state.mDoors.front();
    state.mDoors.erase(state.mDoors.begin());

    Level &level = owner.getLevelFor(mob);
    const BlockState *found = level.peekBlockPtr(block.x, block.y, block.z);
    if (found == nullptr || !isDoor(*found))
        return;
    const BlockState door = *found;
    DoorBlock::toggle(owner, level, block, door, &mob);
}

void DoorAnnotations::_stopBreaking(ServerNetworkHandler &owner, MobActor &mob, BreakDoorAnnotationComponent &state) {
    state.mElapsedTicks = 0;
    if (!mob.getFlags().get(ActorFlag::BreakingObstruction))
        return;
    owner.broadcastLevelEvent(owner.getLevelFor(mob), LevelEventPacket::Event::BlockStopBreak, centerOf(state.mDoor),
                              0);
    setBreaking(owner, mob, false);
}

void DoorAnnotations::_tickBreak(ServerNetworkHandler &owner, MobActor &mob) {
    const PathOptions &options = mob.getNavigation().getOptions();
    const entt::handle entity = mob._entity();
    auto *state = entity.try_get<BreakDoorAnnotationComponent>();
    if (state == nullptr && !options.mBreaksDoors)
        return;

    Level &level = owner.getLevelFor(mob);
    const Path &path = mob.getNavigation().getFollowedPath();
    const BlockState *found = nullptr;
    Vector3i block;
    if (options.mBreaksDoors && !path.isDone()) {
        block = PathTerrain::blockOfPoint(path.current(), mob.getSize().mWidth);
        found = level.peekBlockPtr(block.x, block.y, block.z);
    }
    if (found == nullptr || !canBreak(owner, level, options, *found)) {
        if (state != nullptr) {
            _stopBreaking(owner, mob, *state);
            entity.remove<BreakDoorAnnotationComponent>();
        }
        return;
    }
    if (state == nullptr)
        state = &entity.emplace<BreakDoorAnnotationComponent>();

    const Actor *target = mob.getTarget(owner);
    const uint64_t targetId = target == nullptr ? 0 : target->getRuntimeId();
    if (targetId != state->mTargetId) {
        _stopBreaking(owner, mob, *state);
        state->mTargetId = targetId;
    }
    const int64_t point = (int64_t) path.getIndex();
    if (point != state->mPoint) {
        _stopBreaking(owner, mob, *state);
        state->mHasDoor = false;
        state->mPoint = point;
        return;
    }

    if (mob.getFlags().get(ActorFlag::BreakingObstruction)) {
        if (!mob.isOnGround()) {
            _stopBreaking(owner, mob, *state);
            return;
        }
        if (MobActor::randomRange(1, KNOCK_CHANCE) == 1)
            owner.broadcastLevelEvent(level, LevelEventPacket::Event::SoundZombieWoodenDoor, centerOf(state->mDoor), 0);
        if (state->mElapsedTicks < options.mBreakDoorTicks) {
            ++state->mElapsedTicks;
            return;
        }

        const Vector3i broken = state->mDoor;
        state->mElapsedTicks = 0;
        state->mHasDoor = false;
        setBreaking(owner, mob, false);
        mob.getNavigation().skipPoint();
        if (const BlockState *door = level.peekBlockPtr(broken.x, broken.y, broken.z)) {
            const BlockState brokenState = *door;
            BlockActionHandler::destroyBlock(owner, level, broken, brokenState, false, ItemStack::air(), &mob);
            owner.broadcastLevelEvent(level, LevelEventPacket::Event::SoundZombieDoorCrash, centerOf(broken), 0);
        }
        return;
    }

    if (state->mHasDoor) {
        if (MobActor::randomRange(1, RESUME_CHANCE) != 1)
            return;
    } else {
        if (!isDoor(*found))
            return;
        const size_t next = path.getIndex() + 1;
        const bool inTheWay = next < path.size()
                                      ? blocksWay(level, mob, block, *found, path.current(), path.at(next))
                                      : !isInCell(mob, block);
        if (!inTheWay)
            return;
        state->mDoor = block;
        state->mHasDoor = true;
    }
    owner.broadcastLevelEvent(level, LevelEventPacket::Event::BlockStartBreak, centerOf(state->mDoor),
                              BlockActionHandler::breakSpeedEventData(1.0 / (double) options.mBreakDoorTicks));
    setBreaking(owner, mob, true);
}
