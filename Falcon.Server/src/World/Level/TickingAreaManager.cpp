#include "World/Level/TickingAreaManager.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Utility/UUID.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <algorithm>
#include <random>
#include <utility>

namespace {
    const int32_t CHUNK_SIZE = 16;
    const int32_t CHUNK_SHIFT = 4;
    const uint64_t LOADER_ID_FLAG = 1ULL << 63;
    const char *const DEFAULT_NAME_PREFIX = "Area";

    int64_t packColumn(int32_t chunkX, int32_t chunkZ) {
        return ((int64_t) chunkX << 32) | (uint32_t) chunkZ;
    }
}

int32_t TickingArea::getCenterChunkX() const {
    return ((mMinX + mMaxX) / 2) >> CHUNK_SHIFT;
}

int32_t TickingArea::getCenterChunkZ() const {
    return ((mMinZ + mMaxZ) / 2) >> CHUNK_SHIFT;
}

int32_t TickingArea::getRadius() const {
    return (mMaxX - mMinX) / (2 * CHUNK_SIZE);
}

bool TickingArea::containsChunk(int32_t chunkX, int32_t chunkZ) const {
    if (!mCircle)
        return chunkX >= (mMinX >> CHUNK_SHIFT) && chunkX <= (mMaxX >> CHUNK_SHIFT) && chunkZ >= (mMinZ >> CHUNK_SHIFT)
               && chunkZ <= (mMaxZ >> CHUNK_SHIFT);

    const int32_t dx = chunkX - getCenterChunkX();
    const int32_t dz = chunkZ - getCenterChunkZ();
    const int32_t radius = getRadius();
    return dx * dx + dz * dz <= radius * radius;
}

bool TickingArea::containsBlock(const Vector3i &position) const {
    return containsChunk(position.x >> CHUNK_SHIFT, position.z >> CHUNK_SHIFT);
}

std::vector<int64_t> TickingArea::getColumns() const {
    std::vector<int64_t> columns;
    for (int32_t chunkX = mMinX >> CHUNK_SHIFT; chunkX <= (mMaxX >> CHUNK_SHIFT); ++chunkX) {
        for (int32_t chunkZ = mMinZ >> CHUNK_SHIFT; chunkZ <= (mMaxZ >> CHUNK_SHIFT); ++chunkZ) {
            if (containsChunk(chunkX, chunkZ))
                columns.push_back(packColumn(chunkX, chunkZ));
        }
    }
    return columns;
}

int64_t TickingArea::getChunkCount() const {
    if (mCircle)
        return (int64_t) getColumns().size();
    return ((int64_t) (mMaxX >> CHUNK_SHIFT) - (mMinX >> CHUNK_SHIFT) + 1)
           * ((int64_t) (mMaxZ >> CHUNK_SHIFT) - (mMinZ >> CHUNK_SHIFT) + 1);
}

int64_t TickingArea::getSideChunks() const {
    return std::max((int64_t) (mMaxX >> CHUNK_SHIFT) - (mMinX >> CHUNK_SHIFT) + 1,
                    (int64_t) (mMaxZ >> CHUNK_SHIFT) - (mMinZ >> CHUNK_SHIFT) + 1);
}

Tag TickingArea::toNbt() const {
    Tag data = Tag::ofCompound();
    data.putInt("Dimension", Dimension::toId(mDimension));
    data.putByte("IsCircle", mCircle ? 1 : 0);
    data.putInt("MaxX", mMaxX);
    data.putInt("MaxZ", mMaxZ);
    data.putInt("MinX", mMinX);
    data.putInt("MinZ", mMinZ);
    data.putString("Name", mName);
    data.putByte("Preload", mPreload ? 1 : 0);
    return data;
}

TickingArea TickingArea::fromNbt(const std::string &id, const Tag &data) {
    TickingArea area;
    area.mId = id;
    area.mName = data.getString("Name", std::string());
    area.mDimension = Dimension::fromId(data.getInt("Dimension", 0));
    area.mCircle = data.getByte("IsCircle", 0) != 0;
    area.mMinX = data.getInt("MinX", 0);
    area.mMinZ = data.getInt("MinZ", 0);
    area.mMaxX = data.getInt("MaxX", 0);
    area.mMaxZ = data.getInt("MaxZ", 0);
    area.mPreload = data.getByte("Preload", 0) != 0;
    return area;
}

TickingArea TickingArea::box(const Vector3i &from, const Vector3i &to) {
    TickingArea area;
    area.mMinX = (std::min(from.x, to.x) >> CHUNK_SHIFT) * CHUNK_SIZE;
    area.mMinZ = (std::min(from.z, to.z) >> CHUNK_SHIFT) * CHUNK_SIZE;
    area.mMaxX = (std::max(from.x, to.x) >> CHUNK_SHIFT) * CHUNK_SIZE + CHUNK_SIZE - 1;
    area.mMaxZ = (std::max(from.z, to.z) >> CHUNK_SHIFT) * CHUNK_SIZE + CHUNK_SIZE - 1;
    return area;
}

TickingArea TickingArea::circle(const Vector3i &center, int32_t radius) {
    TickingArea area;
    area.mCircle = true;
    area.mMinX = ((center.x >> CHUNK_SHIFT) - radius) * CHUNK_SIZE;
    area.mMinZ = ((center.z >> CHUNK_SHIFT) - radius) * CHUNK_SIZE;
    area.mMaxX = ((center.x >> CHUNK_SHIFT) + radius) * CHUNK_SIZE;
    area.mMaxZ = ((center.z >> CHUNK_SHIFT) + radius) * CHUNK_SIZE;
    return area;
}

void TickingAreaManager::load(World &world) {
    if (mAttached) {
        for (const TickingArea &area: mAreas)
            _detach(world, area);
        mAttached = false;
    }
    mAreas.clear();
    world.mActiveViews.clear();

    for (const std::pair<std::string, Tag> &entry: world.getLevel(DimensionType::Overworld).loadTickingAreas()) {
        TickingArea area = TickingArea::fromNbt(entry.first, entry.second);
        // a stored area no limit admits would load its chunks at every start: left on disk, not attached
        if (area.mMinX > area.mMaxX || area.mMinZ > area.mMaxZ || area.getSideChunks() > MAX_SIDE_CHUNKS
            || area.getChunkCount() > MAX_SCRIPT_CHUNKS) {
            LOG_WARN(LogAreaID::Server, "Skipped ticking area %s: %lld chunks over the limits", area.mName.c_str(),
                     (long long) area.getChunkCount());
            continue;
        }
        mAreas.push_back(std::move(area));
    }
}

void TickingAreaManager::attach(World &world) {
    if (mAttached)
        return;
    mAttached = true;
    // a synchronous preload can fire plugin callbacks that add or remove areas
    std::vector<std::string> pending;
    pending.reserve(mAreas.size());
    for (const TickingArea &area: mAreas)
        pending.push_back(area.mId);
    for (const std::string &id: pending)
        _attach(world, id);
}

bool TickingAreaManager::hasName(const std::string &name) const {
    return std::any_of(mAreas.begin(), mAreas.end(), [&name](const TickingArea &area) { return area.mName == name; });
}

std::string TickingAreaManager::nextDefaultName() const {
    for (size_t index = 0;; ++index) {
        const std::string name = DEFAULT_NAME_PREFIX + std::to_string(index);
        if (!hasName(name))
            return name;
    }
}

TickingArea TickingAreaManager::add(World &world, TickingArea area) {
    area.mId = _randomId();
    mAreas.push_back(area);
    world.getLevel(DimensionType::Overworld).saveTickingArea(area.mId, area.toNbt());
    if (mAttached)
        _attach(world, area.mId);
    return area;
}

std::vector<TickingArea> TickingAreaManager::remove(World &world,
                                                    const std::function<bool(const TickingArea &)> &match) {
    std::vector<TickingArea> removed;
    for (auto it = mAreas.begin(); it != mAreas.end();) {
        if (!match(*it)) {
            ++it;
            continue;
        }

        world.getLevel(DimensionType::Overworld).eraseTickingArea(it->mId);
        if (mAttached)
            _detach(world, *it);
        removed.push_back(std::move(*it));
        it = mAreas.erase(it);
    }
    return removed;
}

std::vector<TickingArea>
TickingAreaManager::setPreload(World &world, const std::function<bool(const TickingArea &)> &match, bool preload) {
    std::vector<TickingArea> updated;
    for (TickingArea &area: mAreas) {
        if (!match(area))
            continue;

        area.mPreload = preload;
        world.getLevel(DimensionType::Overworld).saveTickingArea(area.mId, area.toNbt());
        updated.push_back(area);
    }
    return updated;
}

void TickingAreaManager::appendColumns(DimensionType dimension, std::vector<int64_t> &columns) const {
    if (!mAttached)
        return;
    for (const TickingArea &area: mAreas) {
        if (area.mDimension != dimension)
            continue;

        const std::vector<int64_t> areaColumns = area.getColumns();
        columns.insert(columns.end(), areaColumns.begin(), areaColumns.end());
    }
}

uint64_t TickingAreaManager::_loaderId(const TickingArea &area) {
    return std::hash<std::string>()(area.mId) | LOADER_ID_FLAG;
}

std::string TickingAreaManager::_randomId() {
    static std::mt19937_64 generator(std::random_device{}());
    uint64_t most = generator();
    uint64_t least = generator();
    most = (most & 0xFFFFFFFFFFFF0FFFULL) | 0x0000000000004000ULL;
    least = (least & 0x3FFFFFFFFFFFFFFFULL) | 0x8000000000000000ULL;
    return Uuid(most, least).toString();
}

void TickingAreaManager::retryPendingLoads(World &world) {
    if (!mAttached)
        return;
    for (const auto &area: mAreas) {
        Level &level = world.getLevel(area.mDimension);
        for (const int64_t column: area.getColumns()) {
            const int32_t x = (int32_t) (column >> 32);
            const int32_t z = (int32_t) (column & 0xffffffff);
            if (!level.isChunkPopulated(x, z))
                level.requestChunkAsync(x, z);
        }
    }
}

void TickingAreaManager::_attach(World &world, const std::string &id) {
    const auto matches = [&id](const TickingArea &area) { return area.mId == id; };
    const auto area = std::find_if(mAreas.begin(), mAreas.end(), matches);
    if (!mAttached || area == mAreas.end())
        return;

    Level &level = world.getLevel(area->mDimension);
    const uint64_t loader = _loaderId(*area);
    const bool preload = area->mPreload;
    const auto columns = area->getColumns();
    world.mActiveViews.clear();
    for (const int64_t column: columns) {
        const int32_t chunkX = (int32_t) (column >> 32);
        const int32_t chunkZ = (int32_t) (column & 0xffffffff);
        level.registerChunkLoader(loader, chunkX, chunkZ);
        if (preload) {
            level.getChunk(chunkX, chunkZ);
            if (!mAttached || std::none_of(mAreas.begin(), mAreas.end(), matches))
                return;
        } else {
            level.requestChunkAsync(chunkX, chunkZ);
        }
    }
}

void TickingAreaManager::_detach(World &world, const TickingArea &area) {
    Level &level = world.getLevel(area.mDimension);
    const uint64_t loader = _loaderId(area);

    for (const int64_t column: area.getColumns())
        level.unregisterChunkLoader(loader, (int32_t) (column >> 32), (int32_t) (column & 0xffffffff));

    world.mActiveViews.clear();
}
