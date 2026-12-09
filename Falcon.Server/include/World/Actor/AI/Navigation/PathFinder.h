#pragma once

#include "World/Actor/AI/Navigation/NodeEvaluator.h"
#include "World/Actor/ActorSize.h"
#include "Core/Math/Vector3f.h"

#include <array>
#include <cstdint>
#include <vector>

class Level;
class MobActor;
class Path;

class PathFinder {
public:
    // the game's budget, 140 nodes with the start; a search expands its start on top of its budget
    static constexpr int32_t MAX_EXPANSIONS = 139;
    static constexpr int32_t MAX_SEARCHES_PER_TICK = 4;

    // one search's bounds
    struct Limits {
        int32_t mMaxExpansions = MAX_EXPANSIONS;
        // nodes this far from the target or farther are dropped, as the game drops them at the follow range;
        // negative leaves the distance free
        float mMaxDistance = -1.0f;
    };

    static PathFinder &get();

    static bool tryReserveSearch(int64_t tick);

    // the game bounds every navigation path by the mob's follow range
    bool findPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options, Path &path);

    // any actor of the given size, a gametest simulated player among them
    bool findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                  const PathOptions &options, const Limits &limits, Path &path);

    // one ray test: callers try it before spending a per-tick search slot
    bool findDirectPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options,
                        Path &path);

private:
    // costs in blocks, as the game's
    struct Node {
        int32_t mX;
        int32_t mY;
        int32_t mZ;
        float mG;
        float mH;
        // the open nodes pop in this order; the node's extra cost counts twice, in its cost and here
        float mF;
        float mExtra;
        int32_t mParent;
        int32_t mHeapIndex;
        bool mClosed;
    };

    // the most new nodes one expansion offers: a ground step's 11, then a swimmer's 18 through the water
    static constexpr uint32_t MAX_OFFERS_PER_EXPANSION = 29;
    // the game keeps every node a search reaches: the table holds a whole search at the game's budget
    static constexpr uint32_t MAX_NODES = 1 + (MAX_EXPANSIONS + 1) * MAX_OFFERS_PER_EXPANSION;
    // at most half full: probes stay short
    static constexpr uint32_t INDEX_CAPACITY = 8192;
    static_assert(MAX_NODES <= INDEX_CAPACITY / 2, "a search at the game's budget would fill the node table");
    static constexpr int32_t NOT_IN_HEAP = -1;

    int32_t _findNode(int32_t x, int32_t y, int32_t z) const;

    // extra: the node's own cost, kept from the first offer; jump: this move's
    void _offer(int32_t x, int32_t y, int32_t z, float extra, float jump, int32_t parent);

    void _expand(int32_t nodeIndex);

    void _expandGround(int32_t nodeIndex);

    void _expandVolume(int32_t nodeIndex, bool swimming);

    float _heuristic(int32_t x, int32_t y, int32_t z) const;

    int64_t _distanceSquaredToTarget(int32_t x, int32_t y, int32_t z) const;

    void _heapPush(int32_t nodeIndex);

    int32_t _heapPop();

    void _siftUp(int32_t heapIndex);

    void _siftDown(int32_t heapIndex);

    void _buildPath(int32_t endIndex, bool reachesTarget, const Vector3f &start, const Vector3f &target, Path &path);

    NodeEvaluator mEvaluator;
    std::vector<Node> mNodes;
    std::vector<int32_t> mHeap;
    std::vector<Vector3f> mChain;
    std::array<int64_t, INDEX_CAPACITY> mIndexKeys{};
    std::array<int32_t, INDEX_CAPACITY> mIndexValues{};
    std::array<uint32_t, INDEX_CAPACITY> mIndexStamps{};
    uint32_t mStamp = 0;
    int32_t mTargetX = 0;
    int32_t mTargetY = 0;
    int32_t mTargetZ = 0;
    // -1: no bound
    int64_t mMaxDistanceSquared = -1;
};
