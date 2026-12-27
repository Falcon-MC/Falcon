#pragma once

#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "World/Level/Dimension/Dimension.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

class World;

struct TickingArea {
    std::string mId;
    std::string mName;
    DimensionType mDimension = DimensionType::Overworld;
    bool mCircle = false;
    int32_t mMinX = 0;
    int32_t mMinZ = 0;
    int32_t mMaxX = 0;
    int32_t mMaxZ = 0;
    bool mPreload = false;

    int32_t getCenterChunkX() const;

    int32_t getCenterChunkZ() const;

    int32_t getRadius() const;

    bool containsChunk(int32_t chunkX, int32_t chunkZ) const;

    bool containsBlock(const Vector3i &position) const;

    std::vector<int64_t> getColumns() const;

    // without listing them
    int64_t getChunkCount() const;

    // chunk columns along the longer side
    int64_t getSideChunks() const;

    Tag toNbt() const;

    static TickingArea fromNbt(const std::string &id, const Tag &data);

    static TickingArea box(const Vector3i &from, const Vector3i &to);

    static TickingArea circle(const Vector3i &center, int32_t radius);
};

class TickingAreaManager {
public:
    static constexpr size_t MAX_AREAS = 10;

    static constexpr int32_t MAX_CHUNKS = 100;

    static constexpr int32_t MAX_RADIUS = 4;

    // TickingAreaErrorReason.SideLengthExceeded: 255 chunks of length or width
    static constexpr int64_t MAX_SIDE_CHUNKS = 255;

    // the game leaves the script limit to the level (maxChunkCount -1 when unset): falcon gives scripts the
    // command's caps, ten areas of a hundred chunks
    static constexpr int64_t MAX_SCRIPT_CHUNKS = (int64_t) MAX_AREAS * MAX_CHUNKS;

    // lists the stored areas; their chunks wait for attach
    void load(World &world);

    void attach(World &world);

    void retryPendingLoads(World &world);

    const std::vector<TickingArea> &getAreas() const {
        return mAreas;
    }

    bool hasName(const std::string &name) const;

    std::string nextDefaultName() const;

    const TickingArea &add(World &world, TickingArea area);

    std::vector<TickingArea> remove(World &world, const std::function<bool(const TickingArea &)> &match);

    std::vector<TickingArea> setPreload(World &world, const std::function<bool(const TickingArea &)> &match,
                                        bool preload);

    void appendColumns(DimensionType dimension, std::vector<int64_t> &columns) const;

private:
    static uint64_t _loaderId(const TickingArea &area);

    static std::string _randomId();

    void _attach(World &world, const TickingArea &area);

    void _detach(World &world, const TickingArea &area);

    std::vector<TickingArea> mAreas;
    bool mAttached = false;
};
