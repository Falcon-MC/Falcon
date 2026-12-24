#include "World/Actor/AI/Navigation/PathFinder.h"

#include "World/Actor/Mob/MobActor.h"

#include <cmath>
#include <cstdint>

namespace {
    const float BLOCK_CENTER = 0.5f;
    // a position is searched from its block, a hair over the floor
    const float BLOCK_FLOOR = 0.05f;
    // the game weighs its straight-line estimate: the search heads for the target before it widens
    const float HEURISTIC_WEIGHT = 1.5f;
    const int32_t NOT_IN_HEAP = -1;

    // the four edges upwards are left out: the game takes a diagonal only between two sides no higher than the node
    const int32_t DIRECTION_COUNT = 14;
    const int32_t UP = 1;
    const int32_t FIRST_SIDE = 2;
    const int32_t FIRST_DIAGONAL = 6;
    const int32_t FIRST_DOWNWARD = 10;
    const Vector3i DIRECTIONS[DIRECTION_COUNT] = {{0, -1, 0},  {0, 1, 0},  {0, 0, -1}, {0, 0, 1},  {-1, 0, 0},
                                                  {1, 0, 0},   {-1, 0, -1}, {-1, 0, 1}, {1, 0, 1},  {1, 0, -1},
                                                  {0, -1, -1}, {-1, -1, 0}, {0, -1, 1}, {1, -1, 0}};
    // the two sides each diagonal cuts between
    const int32_t DIAGONAL_SIDES[][2] = {{2, 4}, {4, 3}, {3, 5}, {5, 2}, {0, 2}, {0, 4}, {0, 3}, {0, 5}};
    // the order of the game's neighbours, which settles equal costs
    const int32_t FREE_ORDER[] = {1, 0, 2, 3, 4, 5};
    const int32_t GROUND_ORDER[] = {2, 5, 3, 4};

    int64_t packPosition(const Vector3i &position) {
        return ((int64_t) (position.x & 0x3FFFFFF) << 38) | ((int64_t) (position.z & 0x3FFFFFF) << 12)
               | (int64_t) (position.y & 0xFFF);
    }

    uint32_t hashPosition(int64_t key) {
        uint64_t value = (uint64_t) key * 0x9E3779B97F4A7C15ull;
        return (uint32_t) (value >> 32);
    }

    int32_t floored(float value) {
        return (int32_t) std::floor(value);
    }

    Vector3i plus(const Vector3i &left, const Vector3i &right) {
        return Vector3i(left.x + right.x, left.y + right.y, left.z + right.z);
    }

    // a move costs its straight-line length, a drop or a climb included
    float lengthOf(const Vector3i &from, const Vector3i &to) {
        const int32_t dx = to.x - from.x;
        const int32_t dy = to.y - from.y;
        const int32_t dz = to.z - from.z;
        const int32_t squared = dx * dx + dy * dy + dz * dz;
        return squared == 1 ? 1.0f : (float) std::sqrt((double) squared);
    }
}

PathFinder &PathFinder::get() {
    static PathFinder finder;
    return finder;
}

bool PathFinder::tryReserveSearch(int64_t tick) {
    static int64_t currentTick = -1;
    static int32_t searches = 0;

    if (tick != currentTick) {
        currentTick = tick;
        searches = 0;
    }

    if (searches >= MAX_SEARCHES_PER_TICK)
        return false;

    searches++;
    return true;
}

bool PathFinder::findPath(Level &level, const MobActor &mob, const Vector3f &target, const PathOptions &options,
                          Path &path, bool exactTarget) {
    Limits limits;
    limits.mMaxDistance = mob.getFollowRange();
    limits.mExactTarget = exactTarget;
    return findPath(level, mob, mob.getSize(), target, options, limits, path);
}

bool PathFinder::findPath(Level &level, const Actor &actor, const ActorSize &size, const Vector3f &target,
                          const PathOptions &options, const Limits &limits, Path &path) {
    path.clear();
    _reset();

    const Vector3f aim = limits.mExactTarget
                                 ? target
                                 : Vector3f((float) floored(target.x) + BLOCK_CENTER,
                                            (float) floored(target.y) + BLOCK_FLOOR,
                                            (float) floored(target.z) + BLOCK_CENTER);
    mEvaluator.prepare(level, actor, size, aim, options);
    mMaxDistanceSquared = limits.mMaxDistance >= 0.0f ? (int64_t) (limits.mMaxDistance * limits.mMaxDistance) : -1;

    PathNodeType startType = PathNodeType::CoveredGround;
    const std::optional<Vector3i> origin = _findStart(actor.getPosition(), size, startType);
    if (!origin.has_value())
        return false;
    mEnd = _findEnd(aim, size);

    // the start stays whatever its distance: the game bounds only the nodes it reaches from there
    const int32_t start = _open(*origin, startType);
    mNodes[start].mH = _heuristic(*origin);
    mNodes[start].mF = mNodes[start].mH;
    _heapPush(start);

    int32_t budget = limits.mMaxExpansions;
    int32_t current = start;
    // a partial path ends on the popped node nearest the target, the first of equals
    int32_t nearest = start;
    bool reached = false;
    while (!mHeap.empty()) {
        current = _heapPop();
        if (mNodes[current].mPosition == mEnd) {
            reached = true;
            break;
        }
        if (mNodes[current].mH < mNodes[nearest].mH)
            nearest = current;

        mNodes[current].mClosed = true;
        _expand(current);
        if (budget-- <= 0)
            break;
    }

    if (!reached && nearest == start)
        return false;

    _buildPath(reached ? current : nearest, reached, size.mWidth, path);
    return true;
}

void PathFinder::_reset() {
    mNodes.clear();
    mHeap.clear();
    // no growth in the middle of a search
    if (mNodes.capacity() < MAX_NODES) {
        mNodes.reserve(MAX_NODES);
        mHeap.reserve(MAX_NODES);
    }

    mStamp++;
    if (mStamp == 0) {
        mIndexStamps.fill(0);
        mStamp = 1;
    }
}

std::optional<Vector3i> PathFinder::_findStart(const Vector3f &position, const ActorSize &size, PathNodeType &type) {
    const PathOptions &options = mEvaluator.getOptions();
    const bool inWater = mEvaluator.isInWater();
    const int32_t x = floored(position.x);
    const int32_t z = floored(position.z);
    const Vector3i corner(floored(position.x - size.mWidth * BLOCK_CENTER), 0,
                          floored(position.z - size.mWidth * BLOCK_CENTER));

    if (options.mCanFly) {
        int32_t y = floored(position.y + BLOCK_CENTER);
        if (options.mCanFloat && inWater) {
            y = floored(position.y);
            while (mEvaluator.isWaterBlock(x, y, z))
                ++y;
        }
        // off the ground or the ceiling it touches
        const bool under = mEvaluator.blocksMotion(x, y - 1, z);
        const bool over = mEvaluator.blocksMotion(x, y + 1, z);
        if (under != over)
            y += under ? 1 : -1;

        type = PathNodeType::Air;
        Vector3i start(x, y, z);
        return mEvaluator.freeStart(start) ? std::optional<Vector3i>(start) : std::nullopt;
    }

    if (options.mCanSwim && inWater) {
        int32_t y = floored(position.y);
        while (y > mEvaluator.getMinY() && mEvaluator.isAir(x, y, z))
            --y;
        if (!mEvaluator.isWater(x, y, z))
            ++y;
        const Vector3i start(corner.x, y, corner.z);
        type = mEvaluator.blockType(start, start, true);
        return start;
    }

    if (!options.mCanWalk)
        return std::nullopt;

    int32_t y = floored(position.y);
    if (options.mCanFloat && inWater) {
        while (mEvaluator.isWater(x, y, z))
            ++y;
        mEvaluator.acceptWater();
    }
    y = _overLava(x, y, z);
    const bool wide = size.mWidth > 1.0f;
    Vector3i start(wide ? corner.x : x, y, wide ? corner.z : z);
    return mEvaluator.freeStart(start) ? std::optional<Vector3i>(start) : std::nullopt;
}

Vector3i PathFinder::_findEnd(const Vector3f &target, const ActorSize &size) {
    const PathOptions &options = mEvaluator.getOptions();
    const int32_t y = floored(target.y + BLOCK_CENTER);
    if (options.mCanFly || (options.mCanSwim && mEvaluator.isInWater()))
        return Vector3i(floored(target.x - size.mWidth * BLOCK_CENTER), y,
                        floored(target.z - size.mWidth * BLOCK_CENTER));

    const int32_t x = floored(target.x);
    const int32_t z = floored(target.z);
    return _groundUnder(target, Vector3i(x, _overLava(x, y, z), z), size.mWidth);
}

Vector3i PathFinder::_groundUnder(const Vector3f &target, const Vector3i &block, float width) {
    if (!mEvaluator.isAir(block.x, block.y - 1, block.z))
        return block;

    const float radius = width * BLOCK_CENTER;
    for (int32_t x = floored(target.x - radius); x <= floored(target.x + radius); ++x) {
        for (int32_t z = floored(target.z - radius); z <= floored(target.z + radius); ++z) {
            if (!mEvaluator.isAir(x, block.y - 1, z))
                return Vector3i(x, block.y, z);
        }
    }

    Vector3i ground = block;
    while (ground.y > mEvaluator.getMinY() && mEvaluator.isAir(ground.x, ground.y - 1, ground.z))
        --ground.y;
    return ground;
}

// the game keeps the feet's block, from which its rules find no way over deep lava: assumed, for a strider rests
// with its feet in it
int32_t PathFinder::_overLava(int32_t x, int32_t y, int32_t z) {
    if (!mEvaluator.getOptions().floatsOnLava())
        return y;
    while (mEvaluator.isLavaBlock(x, y, z))
        ++y;
    return y;
}

int32_t PathFinder::_findNode(const Vector3i &position) const {
    const int64_t key = packPosition(position);
    uint32_t slot = hashPosition(key) & (INDEX_CAPACITY - 1);
    // never more than half full: an empty slot always ends the probe
    while (mIndexStamps[slot] == mStamp) {
        if (mIndexKeys[slot] == key)
            return mIndexValues[slot];
        slot = (slot + 1) & (INDEX_CAPACITY - 1);
    }
    return NONE;
}

int32_t PathFinder::_open(const Vector3i &position, PathNodeType type) {
    const int32_t existing = _findNode(position);
    if (existing != NONE) {
        mNodes[existing].mType = type;
        return existing;
    }
    // only a budget above the game's gets here
    if (mNodes.size() >= MAX_NODES)
        return NONE;

    const int32_t index = (int32_t) mNodes.size();
    mNodes.push_back({position, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, NONE, NOT_IN_HEAP, type, false});

    const int64_t key = packPosition(position);
    uint32_t slot = hashPosition(key) & (INDEX_CAPACITY - 1);
    while (mIndexStamps[slot] == mStamp)
        slot = (slot + 1) & (INDEX_CAPACITY - 1);

    mIndexStamps[slot] = mStamp;
    mIndexKeys[slot] = key;
    mIndexValues[slot] = index;
    return index;
}

int32_t PathFinder::_weigh(int32_t node, const Vector3i &from) {
    if (node == NONE)
        return NONE;

    Node &found = mNodes[node];
    found.mExtra += mEvaluator.costOf(found.mType, found.mPosition);
    found.mJump = mEvaluator.jumpCost(from, found.mPosition);
    return node;
}

int32_t PathFinder::_reach(const Vector3i &from, const Vector3i &at, float step, bool climbs) {
    const PathOptions &options = mEvaluator.getOptions();
    PathNodeType type = mEvaluator.bodyType(from, at, climbs);
    if (options.mCanFly) {
        if (type != PathNodeType::Ground && type != PathNodeType::CoveredGround && type != PathNodeType::Air)
            return NONE;
        if (options.mAvoidDamageBlocks && mEvaluator.isNearHarm(at, false))
            return NONE;

        const int32_t node = _open(at, type);
        // the game weighs the node of a flier twice
        if (node != NONE)
            mNodes[node].mExtra += mEvaluator.costOf(type, at);
        return _weigh(node, from);
    }
    if (type == PathNodeType::Breakable || type == PathNodeType::CoveredGround)
        return _weigh(_open(at, type), from);

    Vector3i found = at;
    if (type < PathNodeType::Ground) {
        if (step <= 0.0f)
            return NONE;
        type = mEvaluator.stepUp(from, found, step, climbs);
        if (type == PathNodeType::Blocked)
            return NONE;
    }

    float extra = 0.0f;
    type = mEvaluator.settle(from, found, type, climbs, extra);
    const int32_t node = _open(found, type);
    if (node != NONE)
        mNodes[node].mExtra += extra;
    return _weigh(node, from);
}

int32_t PathFinder::_reachWater(const Vector3i &from, const Vector3i &at) {
    const std::optional<PathNodeType> type = mEvaluator.swimType(from, at);
    return type.has_value() ? _open(at, *type) : NONE;
}

bool PathFinder::_isTooFar(const Vector3i &position) const {
    return mMaxDistanceSquared >= 0 && _distanceSquaredToEnd(position) >= mMaxDistanceSquared;
}

bool PathFinder::_isWorth(int32_t from, int32_t direction) {
    const Vector3i &here = mNodes[from].mPosition;
    const Vector3i there = plus(here, DIRECTIONS[direction]);
    const bool tooFar = _isTooFar(there);
    const int32_t existing = _findNode(there);
    if (existing == NONE)
        return !tooFar;

    Node &node = mNodes[existing];
    if (node.mClosed)
        return false;
    if (tooFar) {
        node.mClosed = true;
        return false;
    }
    return node.mHeapIndex == NOT_IN_HEAP || node.mG > lengthOf(here, there) + mNodes[from].mG;
}

void PathFinder::_expand(int32_t nodeIndex) {
    const PathOptions &options = mEvaluator.getOptions();
    const bool walksOnly = options.mCanWalk && !options.mCanSwim && !options.mCanFly;
    uint32_t worth = 0;
    for (int32_t direction = walksOnly ? FIRST_SIDE : 0; direction < (walksOnly ? FIRST_DOWNWARD : DIRECTION_COUNT);
         ++direction) {
        if (_isWorth(nodeIndex, direction))
            worth |= 1u << direction;
    }

    mNeighbourCount = 0;
    const Vector3i here = mNodes[nodeIndex].mPosition;
    if (options.mCanSwim && (mEvaluator.isLavaBlock(here.x, here.y, here.z) || mEvaluator.isWater(here.x, here.y, here.z)))
        _expandWater(nodeIndex, worth);
    if (options.mCanFly)
        _expandAir(nodeIndex, worth);
    if (options.mCanWalk)
        _expandGround(nodeIndex, worth);

    for (uint32_t index = 0; index < mNeighbourCount; ++index)
        _relax(mNeighbours[index], nodeIndex);
}

void PathFinder::_expandWater(int32_t nodeIndex, uint32_t worth) {
    const Vector3i here = mNodes[nodeIndex].mPosition;
    const int32_t parent = mNodes[nodeIndex].mParent;
    Sides sides;
    sides.fill(NONE);

    for (const int32_t direction: FREE_ORDER) {
        if ((worth & (1u << direction)) != 0)
            _offerSide(direction, _reachWater(here, plus(here, DIRECTIONS[direction])), parent, sides);
    }
    for (int32_t direction = FIRST_DIAGONAL; direction < DIRECTION_COUNT; ++direction) {
        if ((worth & (1u << direction)) != 0 && _hasSides(direction, nodeIndex, sides))
            _offer(_reachWater(here, plus(here, DIRECTIONS[direction])));
    }
}

void PathFinder::_expandAir(int32_t nodeIndex, uint32_t worth) {
    const Vector3i here = mNodes[nodeIndex].mPosition;
    const int32_t parent = mNodes[nodeIndex].mParent;
    Sides sides;
    sides.fill(NONE);

    for (const int32_t direction: FREE_ORDER) {
        if ((worth & (1u << direction)) != 0)
            _offerSide(direction, _reach(here, plus(here, DIRECTIONS[direction]), 0.0f, false), parent, sides);
    }
    for (int32_t direction = FIRST_DIAGONAL; direction < DIRECTION_COUNT; ++direction) {
        if ((worth & (1u << direction)) != 0 && _hasSides(direction, nodeIndex, sides))
            _offer(_reach(here, plus(here, DIRECTIONS[direction]), 0.0f, true));
    }
}

void PathFinder::_expandGround(int32_t nodeIndex, uint32_t worth) {
    const Vector3i here = mNodes[nodeIndex].mPosition;
    const int32_t parent = mNodes[nodeIndex].mParent;
    const Vector3i above = plus(here, DIRECTIONS[UP]);

    // up only from a place with room over it
    const PathNodeType room = mEvaluator.bodyType(here, above, true);
    const bool wet = room == PathNodeType::Water || room == PathNodeType::CoveredGround;
    const bool canRise = room == PathNodeType::Ground || room == PathNodeType::Climbable
                         || (wet && mEvaluator.getOptions().mIsAmphibious);
    const float step = canRise ? mEvaluator.getStep() : 0.0f;

    Sides sides;
    sides.fill(NONE);
    for (const int32_t direction: GROUND_ORDER) {
        if ((worth & (1u << direction)) != 0)
            _offerSide(direction, _reach(here, plus(here, DIRECTIONS[direction]), step, false), parent, sides);
    }

    if (step > 0.0f) {
        const Vector3i before = parent == NONE ? here : mNodes[parent].mPosition;
        if (mEvaluator.blockType(before, here, true) == PathNodeType::Climbable) {
            const int32_t up = _reach(here, above, step - 1.0f, true);
            if (up != parent)
                _offer(up);
        }
    }

    for (int32_t direction = FIRST_DIAGONAL; direction < FIRST_DOWNWARD; ++direction) {
        if ((worth & (1u << direction)) != 0 && _hasSides(direction, nodeIndex, sides))
            _offer(_reach(here, plus(here, DIRECTIONS[direction]), step, true));
    }
}

void PathFinder::_offerSide(int32_t direction, int32_t node, int32_t parent, Sides &sides) {
    if (node == NONE || node == parent)
        return;

    sides[(size_t) direction] = node;
    _offer(node);
}

// past a drop: a side lower than the node lets the diagonal through even when it is refused itself
bool PathFinder::_hasSides(int32_t direction, int32_t nodeIndex, const Sides &sides) const {
    const int32_t y = mNodes[nodeIndex].mPosition.y;
    for (const int32_t side: DIAGONAL_SIDES[direction - FIRST_DIAGONAL]) {
        const int32_t index = sides[(size_t) side];
        if (index == NONE)
            return false;
        const Node &node = mNodes[index];
        if (node.mPosition.y > y || (node.mPosition.y == y && node.mExtra < 0.0f))
            return false;
    }
    return true;
}

void PathFinder::_offer(int32_t node) {
    if (node == NONE || mNodes[node].mExtra < 0.0f || mNodes[node].mClosed)
        return;

    if (_isTooFar(mNodes[node].mPosition)) {
        mNodes[node].mClosed = true;
        return;
    }
    if (mNeighbourCount < MAX_NEIGHBOURS)
        mNeighbours[mNeighbourCount++] = node;
}

void PathFinder::_relax(int32_t nodeIndex, int32_t fromIndex) {
    const Node &from = mNodes[fromIndex];
    Node &node = mNodes[nodeIndex];
    const float g = lengthOf(from.mPosition, node.mPosition) + from.mG + node.mExtra + node.mJump;
    if (node.mHeapIndex == NOT_IN_HEAP) {
        node.mParent = fromIndex;
        node.mG = g;
        node.mH = _heuristic(node.mPosition);
        node.mF = node.mExtra + node.mH + g;
        _heapPush(nodeIndex);
        return;
    }
    if (node.mG <= g)
        return;

    const float before = node.mF;
    node.mParent = fromIndex;
    node.mG = g;
    node.mF = node.mExtra + node.mH + g;
    // its own cost may have grown since: the node can go either way
    if (node.mF < before)
        _siftUp(node.mHeapIndex);
    else
        _siftDown(node.mHeapIndex);
}

float PathFinder::_heuristic(const Vector3i &position) const {
    const float dx = (float) (mEnd.x - position.x);
    const float dy = (float) (mEnd.y - position.y);
    const float dz = (float) (mEnd.z - position.z);
    return std::sqrt(dx * dx + dy * dy + dz * dz) * HEURISTIC_WEIGHT;
}

int64_t PathFinder::_distanceSquaredToEnd(const Vector3i &position) const {
    const int64_t dx = position.x - mEnd.x;
    const int64_t dy = position.y - mEnd.y;
    const int64_t dz = position.z - mEnd.z;
    return dx * dx + dy * dy + dz * dz;
}

void PathFinder::_heapPush(int32_t nodeIndex) {
    mNodes[nodeIndex].mHeapIndex = (int32_t) mHeap.size();
    mHeap.push_back(nodeIndex);
    _siftUp(mNodes[nodeIndex].mHeapIndex);
}

int32_t PathFinder::_heapPop() {
    const int32_t top = mHeap.front();
    const int32_t last = mHeap.back();
    mHeap.pop_back();
    mNodes[top].mHeapIndex = NOT_IN_HEAP;

    if (!mHeap.empty()) {
        mHeap[0] = last;
        mNodes[last].mHeapIndex = 0;
        _siftDown(0);
    }
    return top;
}

// the game's heap orders by f alone: a node never passes a parent of equal f
void PathFinder::_siftUp(int32_t heapIndex) {
    const int32_t moved = mHeap[heapIndex];
    const float f = mNodes[moved].mF;
    while (heapIndex > 0) {
        const int32_t parent = (heapIndex - 1) / 2;
        if (mNodes[mHeap[parent]].mF <= f)
            break;

        mHeap[heapIndex] = mHeap[parent];
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        heapIndex = parent;
    }
    mHeap[heapIndex] = moved;
    mNodes[moved].mHeapIndex = heapIndex;
}

// two children of equal f: the game takes the right one
void PathFinder::_siftDown(int32_t heapIndex) {
    const int32_t moved = mHeap[heapIndex];
    const float f = mNodes[moved].mF;
    const int32_t size = (int32_t) mHeap.size();
    while (true) {
        const int32_t left = heapIndex * 2 + 1;
        if (left >= size)
            break;

        const int32_t right = left + 1;
        const int32_t child = right < size && mNodes[mHeap[right]].mF <= mNodes[mHeap[left]].mF ? right : left;
        if (mNodes[mHeap[child]].mF >= f)
            break;

        mHeap[heapIndex] = mHeap[child];
        mNodes[mHeap[heapIndex]].mHeapIndex = heapIndex;
        heapIndex = child;
    }
    mHeap[heapIndex] = moved;
    mNodes[moved].mHeapIndex = heapIndex;
}

void PathFinder::_buildPath(int32_t endIndex, bool reachesTarget, float width, Path &path) {
    mChain.clear();
    for (int32_t index = endIndex; index != NONE; index = mNodes[index].mParent)
        mChain.push_back(index);

    // a node is the low corner of the blocks the body fills: the mob walks to their middle
    const float middle = (float) floored(width + 1.0f) * BLOCK_CENTER;
    for (auto index = mChain.rbegin(); index != mChain.rend(); ++index) {
        const Node &node = mNodes[*index];
        const float lift = node.mType == PathNodeType::Air ? BLOCK_CENTER : 0.0f;
        path.add(Vector3f((float) node.mPosition.x + middle, (float) node.mPosition.y + lift,
                          (float) node.mPosition.z + middle),
                 node.mType);
    }
    path.setReachesTarget(reachesTarget);
}
