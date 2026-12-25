#pragma once

#include "World/Actor/AI/Navigation/NodeEvaluator.h"
#include "World/Actor/AI/Navigation/Path.h"
#include "World/Actor/ActorSize.h"
#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

class Level;
class MobActor;

class PathFinder {
public:
    // the game's budget, 140 nodes with the start; a search expands its start on top of its budget
    static constexpr int32_t MAX_EXPANSIONS = 139;
    // the game has no such limit, a path asked for is searched at once: here it keeps a huge crowd from holding a tick
    static constexpr int32_t MAX_SEARCHES_PER_TICK = 16;

    // one search's bounds
    struct Limits {
        int32_t mMaxExpansions = MAX_EXPANSIONS;
        // nodes this far from the target or farther are dropped, as the game drops them at the follow range;
        // negative leaves the distance free
        float mMaxDistance = -1.0f;
        // the target is where an actor stands, not a block: feet over half a block high count for the block above
        bool mExactTarget = false;
    };

    static PathFinder &get();

    static bool tryReserveSearch(int64_t tick);

    // to the block of `target`, bound by the mob's follow range as every navigation path of the game; the path
    // starts with the mob's own node and holds every node to its end
    bool findPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options, Path &path,
                  bool exactTarget = false);

    // any actor of the given size, a gametest simulated player among them
    bool findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                  const PathOptions &options, const Limits &limits, Path &path);

private:
    // costs in blocks, as the game's
    struct Node {
        Vector3i mPosition;
        float mG;
        float mH;
        // the open nodes pop in this order; the node's own cost counts twice, in its cost and here
        float mF;
        // its own cost, adding up at each look at it, and the one of the jump to it; negative: refused for good
        float mExtra;
        float mJump;
        int32_t mParent;
        int32_t mHeapIndex;
        PathNodeType mType;
        bool mClosed;
    };

    // by direction: the nodes the diagonals between them need
    using Sides = std::array<int32_t, 6>;

    static constexpr int32_t NONE = -1;
    // the most nodes one expansion opens: 14 through the water, 14 through the air, 9 on the ground
    static constexpr uint32_t MAX_OPENED = 37;
    // the game keeps every node a search reaches: the table holds a whole search at the game's budget
    static constexpr uint32_t MAX_NODES = 1 + (MAX_EXPANSIONS + 1) * MAX_OPENED;
    // at most half full: probes stay short
    static constexpr uint32_t INDEX_CAPACITY = 16384;
    static_assert(MAX_NODES <= INDEX_CAPACITY / 2, "a search at the game's budget would fill the node table");
    // the neighbours one expansion weighs, the next ones are left out
    static constexpr uint32_t MAX_NEIGHBOURS = 32;

    void _reset();

    std::optional<Vector3i> _findStart(const Vector3f &position, const ActorSize &size, PathNodeType &type);

    Vector3i _findEnd(const Vector3f &target, const ActorSize &size);

    // the ground of a walker's target: the first block of its width with something under it, else the column down
    Vector3i _groundUnder(const Vector3f &target, const Vector3i &block, float width);

    // a mob floating on lava: the first y over the lava column through y
    int32_t _overLava(int32_t x, int32_t y, int32_t z);

    int32_t _findNode(const Vector3i &position) const;

    // the node there, of that type from now on; NONE when the table is full
    int32_t _open(const Vector3i &position, PathNodeType type);

    int32_t _weigh(int32_t node, const Vector3i &from);

    // the node a mob gets to in that direction, higher or lower than asked; it can be a refused one
    int32_t _reach(const Vector3i &from, const Vector3i &at, float step, bool climbs);

    int32_t _reachWater(const Vector3i &from, const Vector3i &at);

    // a move worth trying: inside the distance bound, to a place not reached at a lower cost already
    bool _isWorth(int32_t from, int32_t direction);

    bool _isTooFar(const Vector3i &position) const;

    void _expand(int32_t nodeIndex);

    void _expandWater(int32_t nodeIndex, uint32_t worth);

    void _expandAir(int32_t nodeIndex, uint32_t worth);

    void _expandGround(int32_t nodeIndex, uint32_t worth);

    // keeps the node for the diagonals and offers it
    void _offerSide(int32_t direction, int32_t node, int32_t parent, Sides &sides);

    bool _hasSides(int32_t direction, int32_t nodeIndex, const Sides &sides) const;

    void _offer(int32_t node);

    void _relax(int32_t node, int32_t from);

    float _heuristic(const Vector3i &position) const;

    int64_t _distanceSquaredToEnd(const Vector3i &position) const;

    void _heapPush(int32_t nodeIndex);

    int32_t _heapPop();

    void _siftUp(int32_t heapIndex);

    void _siftDown(int32_t heapIndex);

    void _buildPath(int32_t endIndex, bool reachesTarget, float width, Path &path);

    NodeEvaluator mEvaluator;
    std::vector<Node> mNodes;
    std::vector<int32_t> mHeap;
    std::vector<int32_t> mChain;
    std::array<int32_t, MAX_NEIGHBOURS> mNeighbours{};
    uint32_t mNeighbourCount = 0;
    std::array<int64_t, INDEX_CAPACITY> mIndexKeys{};
    std::array<int32_t, INDEX_CAPACITY> mIndexValues{};
    std::array<uint32_t, INDEX_CAPACITY> mIndexStamps{};
    uint32_t mStamp = 0;
    Vector3i mEnd;
    // -1: no bound
    int64_t mMaxDistanceSquared = -1;
};
