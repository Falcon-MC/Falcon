#pragma once

#include "World/Level/Block/Block.h"

#include <optional>
#include <string>

class LevelChunk;

class PortalBlock final : public Block {
public:
    static constexpr int32_t PORTAL_SEARCH_RADIUS = 128;

    static constexpr int32_t MAX_PORTAL_SIZE = 23;

    static constexpr int32_t NETHER_ROOF_LIMIT = 115;

    explicit PortalBlock(const Block &block) : Block(block) {}

    static bool matches(const std::string &identifier);

    bool canSurvive(Level &level, const Vector3i &position, const BlockState &state) const override;

    void onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                            const BlockState &state) const override;

    bool hearsActorsInside() const override {
        return true;
    }

    void onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                       const BlockState &state) const override;

    bool hasRandomTick() const override {
        return true;
    }

    void onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                      const BlockState &state) const override;

    bool usesBlockTicks() const override {
        return true;
    }

    void onQueuedTick(LiquidPhysicsSystem &ticks, const Vector3i &position, const BlockState &state) const override;

    // where a zombified piglin steps out of the portal: over the first block under it, one in front of the frame
    static std::optional<Vector3f> findPiglinPlace(Level &level, const Vector3i &position, const BlockState &state);

    static bool spawnPortal(Level &level, const Vector3i &position, ServerNetworkHandler *owner);

    static std::optional<Vector3i> findPortalInChunk(const LevelChunk &chunk, const Vector3i &origin,
                                                     int32_t minY, int32_t maxY);

private:
    static Vector3i findLanding(Level &destination, const Vector3i &origin);
};
