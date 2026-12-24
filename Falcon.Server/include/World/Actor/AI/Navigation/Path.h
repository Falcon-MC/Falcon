#pragma once

#include "Core/Math/Vector3f.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// what a search finds at a node, the game's values: only the positive ones hold a mob
enum class PathNodeType : int8_t {
    Stairs = -7,
    Honey = -6,
    Danger = -5,
    Hot = -4,
    Fence = -3,
    Lava = -2,
    AvoidedWater = -1,
    Blocked = 0,
    Breakable = 1,
    Ground = 2,
    // water, a carpet, a chest or a portal among the blocks of the body; for a swimmer, water over a solid block
    CoveredGround = 3,
    Climbable = 4,
    Water = 5,
    Breach = 6,
    Air = 7,
    Door = 8
};

class Path {
public:
    void clear() {
        mWaypoints.clear();
        mTypes.clear();
        mIndex = 0;
        mReachesTarget = false;
    }

    void add(const Vector3f &waypoint, PathNodeType type = PathNodeType::Ground) {
        mWaypoints.push_back(waypoint);
        mTypes.push_back(type);
    }

    bool isDone() const {
        return mIndex >= mWaypoints.size();
    }

    const Vector3f &current() const {
        return mWaypoints[mIndex];
    }

    void advance() {
        mIndex++;
    }

    size_t getIndex() const {
        return mIndex;
    }

    void setIndex(size_t index) {
        mIndex = index;
    }

    size_t size() const {
        return mWaypoints.size();
    }

    // drops the points past the first `size`; a longer size changes nothing
    void truncate(size_t size) {
        if (size >= mWaypoints.size())
            return;
        mWaypoints.erase(mWaypoints.begin() + (std::ptrdiff_t) size, mWaypoints.end());
        mTypes.erase(mTypes.begin() + (std::ptrdiff_t) size, mTypes.end());
    }

    const Vector3f &at(size_t index) const {
        return mWaypoints[index];
    }

    PathNodeType getType(size_t index) const {
        return mTypes[index];
    }

    bool isEmpty() const {
        return mWaypoints.empty();
    }

    const Vector3f &last() const {
        return mWaypoints.back();
    }

    const std::vector<Vector3f> &getWaypoints() const {
        return mWaypoints;
    }

    bool reachesTarget() const {
        return mReachesTarget;
    }

    void setReachesTarget(bool reachesTarget) {
        mReachesTarget = reachesTarget;
    }

private:
    std::vector<Vector3f> mWaypoints;
    std::vector<PathNodeType> mTypes;
    size_t mIndex = 0;
    bool mReachesTarget = false;
};
