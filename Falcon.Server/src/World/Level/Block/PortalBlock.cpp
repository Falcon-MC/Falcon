#include "World/Level/Block/PortalBlock.h"

#include "Server/PropertiesSettings.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockClassRegistry.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/LavaBlock.h"
#include "World/Level/Block/PortalHelpers.h"
#include "World/Level/Block/Systems/LiquidPhysicsSystem.h"
#include "World/Level/Block/Systems/RandomTickSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/WaterBlock.h"
#include "World/Level/Dimension/Dimension.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/World.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemStack.h"
#include "Protocol/Types/StartGameTypes.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <string>
#include <tuple>
#include <vector>

FALCON_REGISTER_BLOCK(PortalBlock, 5);

using namespace PortalHelpers;

struct NetherPortalSearch {
    uint32_t mWorldId;
    DimensionType mSourceDimension;
    Vector3i mLanding;
    std::vector<std::pair<int32_t, int32_t>> mColumns;
    std::vector<Vector3i> mUnloadedCandidates;
    std::future<std::vector<Vector3i>> mSavedPortals;
};

namespace {
    const char *BEDROCK_IDENTIFIER = "minecraft:bedrock";
    const int PIGLIN_ODDS = 2000;

    Vector3i portalOrigin(const Vector3f &position, DimensionType target) {
        const int32_t scale = (int32_t) Dimension::NETHER_COORDINATE_SCALE;
        const int32_t x = (int32_t) std::floor(position.x);
        const int32_t z = (int32_t) std::floor(position.z);
        return target == DimensionType::Nether ? Vector3i(x / scale, 0, z / scale)
                                               : Vector3i(x * scale, 0, z * scale);
    }

    auto portalRank(const Vector3i &origin, const Vector3i &portal) {
        const int64_t dx = (int64_t) portal.x - origin.x;
        const int64_t dy = (int64_t) portal.y - origin.y;
        const int64_t dz = (int64_t) portal.z - origin.z;
        return std::tuple(dx * dx + dz * dz, dy * dy, portal.x >> 4, portal.z >> 4, portal.x, portal.z, portal.y);
    }

    bool requestPortalSite(Level &level, const Vector3i &landing) {
        bool ready = true;
        for (int32_t x = (landing.x - 2) >> 4; x <= (landing.x + 4) >> 4; ++x) {
            for (int32_t z = (landing.z - 1) >> 4; z <= (landing.z + 1) >> 4; ++z)
                ready = level.requestChunkAsync(x, z) && ready;
        }
        return ready;
    }
}

bool PortalBlock::matches(const std::string &identifier) {
    return identifier == PORTAL_IDENTIFIER;
}

bool PortalBlock::canSurvive(Level &level, const Vector3i &position, const BlockState &state) const {
    const bool alongX = stateText(state, "portal_axis") != "z";

    const Vector3i sides[4] = {Vector3i(position.x, position.y - 1, position.z),
                               Vector3i(position.x, position.y + 1, position.z),
                               alongX ? Vector3i(position.x - 1, position.y, position.z)
                                      : Vector3i(position.x, position.y, position.z - 1),
                               alongX ? Vector3i(position.x + 1, position.y, position.z)
                                      : Vector3i(position.x, position.y, position.z + 1)};

    for (const Vector3i &side: sides) {
        const std::string identifier = identifierAt(level, side.x, side.y, side.z);
        if (identifier != PORTAL_IDENTIFIER && identifier != OBSIDIAN_IDENTIFIER)
            return false;
    }

    return true;
}

void PortalBlock::onNeighbourChanged(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                     const BlockState &state) const {
    if (canSurvive(level, position, state))
        return;

    BlockActionHandler::destroyBlock(owner, level, position, state, false, ItemStack::air());
}

void PortalBlock::onActorInside(ServerNetworkHandler &owner, Actor &actor, const Vector3i &position,
                                const BlockState &state) const {
    (void) position;
    (void) state;

    if (actor.getLastPortalTick() == owner.getCurrentTick())
        return;

    actor.setLastPortalTick(owner.getCurrentTick());
    // an actor that crossed has to leave the portal first
    if (actor.getPortalCooldown() > 0) {
        actor.restartPortalCooldown();
        return;
    }

    // enable-nether off: the portal stays, it just leads nowhere
    Level &from = owner.getLevelFor(actor);
    if (from.getDimensionType() == DimensionType::Overworld && !owner.getWorldOf(from).hasLevel(DimensionType::Nether))
        return;

    if (actor.getPortalTicks() < actor.getPortalWaitTime()) {
        actor.setPortalTicks(actor.getPortalTicks() + 1);
        return;
    }

    // a portal takes neither a rider nor what it rides
    if (actor.isRiding() || actor.hasPassengers()) {
        actor.restartPortalCooldown();
        return;
    }

    Level &level = owner.getLevelFor(actor);
    const DimensionType current = level.getDimensionType();
    if (current != DimensionType::Overworld && current != DimensionType::Nether)
        return;

    const DimensionType target = current == DimensionType::Overworld ? DimensionType::Nether : DimensionType::Overworld;
    Level &destination = owner.getWorldOf(level).getLevel(target);

    auto &search = actor.mPortalSearch;
    if (search != nullptr && (search->mWorldId != level.getWorldId() || search->mSourceDimension != current))
        search.reset();

    if (search == nullptr) {
        const Vector3i origin = portalOrigin(actor.getPosition(), target);
        if (!destination.requestChunkAsync(origin.x >> 4, origin.z >> 4))
            return;

        auto next = std::make_shared<NetherPortalSearch>();
        next->mWorldId = level.getWorldId();
        next->mSourceDimension = current;
        next->mLanding = findLanding(destination, origin);
        std::vector<std::pair<int32_t, int32_t>> unloaded;
        for (int32_t x = (origin.x - PORTAL_SEARCH_RADIUS) >> 4; x <= (origin.x + PORTAL_SEARCH_RADIUS) >> 4; ++x) {
            for (int32_t z = (origin.z - PORTAL_SEARCH_RADIUS) >> 4; z <= (origin.z + PORTAL_SEARCH_RADIUS) >> 4; ++z) {
                next->mColumns.emplace_back(x, z);
                if (!destination.isChunkResident(x, z))
                    unloaded.emplace_back(x, z);
            }
        }
        if (!unloaded.empty() && destination.isStorageOpen()) {
            next->mSavedPortals = destination.requestSavedPortals(next->mLanding, std::move(unloaded));
            if (!next->mSavedPortals.valid())
                return;

            // a column can unload while the worker is searching the other columns
            for (const auto &[x, z]: next->mColumns) {
                if (const LevelChunk *chunk = destination.peekChunkPtr(x, z)) {
                    if (auto portal = findPortalInChunk(*chunk, next->mLanding, destination.getMinY(),
                                                       destination.getMaxY()))
                        next->mUnloadedCandidates.push_back(*portal);
                }
            }
        }
        search = std::move(next);
    }

    if (search->mSavedPortals.valid()) {
        if (search->mSavedPortals.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
            return;
        try {
            const auto saved = search->mSavedPortals.get();
            search->mUnloadedCandidates.insert(search->mUnloadedCandidates.end(), saved.begin(), saved.end());
        } catch (...) {
            search.reset();
            return;
        }
    }

    const Vector3i landing = search->mLanding;
    std::optional<Vector3i> nearest;
    const auto consider = [&](const Vector3i &portal) {
        if (!nearest || portalRank(landing, portal) < portalRank(landing, *nearest))
            nearest = portal;
    };

    for (const Vector3i &portal: search->mUnloadedCandidates) {
        if (!destination.isChunkResident(portal.x >> 4, portal.z >> 4))
            consider(portal);
    }
    for (const auto &[x, z]: search->mColumns) {
        const LevelChunk *chunk = destination.peekChunkPtr(x, z);
        if (chunk == nullptr)
            continue;
        if (auto portal = findPortalInChunk(*chunk, landing, destination.getMinY(), destination.getMaxY()))
            consider(*portal);
    }

    Vector3f arrival;
    if (nearest) {
        // once resident, its live state replaces the disk result on the next tick
        if (!destination.requestChunkAsync(nearest->x >> 4, nearest->z >> 4))
            return;
        arrival = Vector3f((float) nearest->x + 0.5f, (float) nearest->y, (float) nearest->z + 0.5f);
    } else {
        if (!requestPortalSite(destination, landing))
            return;
        if (!spawnPortal(destination, landing, &owner)) {
            search.reset();
            actor.restartPortalCooldown();
            return;
        }
        arrival = Vector3f((float) landing.x + 1.0f, (float) landing.y + 1.0f, (float) landing.z + 0.5f);
    }

    search.reset();
    actor.restartPortalCooldown();
    owner.changeActorLevel(actor, destination, arrival, DimensionChangeCause::Portal);
}

std::optional<Vector3f> PortalBlock::findPiglinPlace(Level &level, const Vector3i &position, const BlockState &state) {
    int32_t y = position.y;
    const BlockState *floor = level.peekBlockPtr(position.x, y, position.z);
    while (y > 0 && floor != nullptr && !BlockSupport::isSolid(*floor))
        floor = level.peekBlockPtr(position.x, --y, position.z);
    const BlockState *above = level.peekBlockPtr(position.x, y + 1, position.z);
    if (y <= 0 || floor == nullptr || above == nullptr || BlockSupport::isSolid(*above))
        return std::nullopt;

    const std::string axis = stateText(state, "portal_axis");
    return Vector3f((float) position.x + (axis == "z" ? 1.5f : 0.5f), (float) y + 1.1f,
                    (float) position.z + (axis == "x" ? 1.5f : 0.5f));
}

// overworld portals let zombified piglins out: one tick in 2000 on easy, two on normal, three on hard
void PortalBlock::onRandomTick(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                               const BlockState &state) const {
    const Difficulty difficulty = owner.getProperties().getDifficulty();
    if (level.getDimensionType() != DimensionType::Overworld || !level.getGameRules().getBool("domobspawning")
        || RandomTickSystem::nextInt(PIGLIN_ODDS) >= (int) difficulty)
        return;

    // it does not walk straight back in
    if (const std::optional<Vector3f> place = findPiglinPlace(level, position, state))
        owner.spawnActor(level, "minecraft:zombie_pigman", *place,
                         [](ServerActor &actor) { actor.restartPortalCooldown(); });
}

// the game does the same on a tick waiting in the chunk: farms are built on it
void PortalBlock::onQueuedTick(LiquidPhysicsSystem &ticks, const Vector3i &position, const BlockState &state) const {
    if (ServerNetworkHandler *owner = ticks.getLevel().getOwner())
        onRandomTick(*owner, ticks.getLevel(), position, state);
}

bool PortalBlock::spawnPortal(Level &level, const Vector3i &position, ServerNetworkHandler *owner) {
    // the cleared space is larger than the frame and must be checked before the first block is removed
    for (int dx = -2; dx <= 4; ++dx) {
        for (int dz = -1; dz <= 1; ++dz) {
            if (level.isSpawnProtected(Vector3i(position.x + dx, position.y, position.z + dz)))
                return false;
        }
    }

    int32_t x = position.x;
    int32_t y = position.y;
    int32_t z = position.z;

    const BlockState air((std::string(AIR_IDENTIFIER)));
    const BlockState obsidian((std::string(OBSIDIAN_IDENTIFIER)));
    const BlockState portal = makePortalState("x");

    for (int32_t offsetX = -2; offsetX <= 4; ++offsetX) {
        for (int32_t offsetY = -1; offsetY <= 5; ++offsetY) {
            for (int32_t offsetZ = -1; offsetZ <= 1; ++offsetZ) {
                const Vector3i target(x + offsetX, y + offsetY, z + offsetZ);

                if (!isInsideLevel(level, target))
                    continue;

                if (identifierAt(level, target.x, target.y, target.z) == BEDROCK_IDENTIFIER)
                    continue;

                writeBlock(level, target, air, owner);
            }
        }
    }

    x -= 1;
    z -= 1;

    writeBlock(level, Vector3i(x + 1, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 2, y, z), obsidian, owner);

    z++;
    writeBlock(level, Vector3i(x, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 1, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 2, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 3, y, z), obsidian, owner);

    z++;
    writeBlock(level, Vector3i(x + 1, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 2, y, z), obsidian, owner);

    z--;

    for (int32_t i = 0; i < 3; ++i) {
        y++;
        writeBlock(level, Vector3i(x, y, z), obsidian, owner);
        writeBlock(level, Vector3i(x + 1, y, z), portal, owner);
        writeBlock(level, Vector3i(x + 2, y, z), portal, owner);
        writeBlock(level, Vector3i(x + 3, y, z), obsidian, owner);
    }

    y++;
    writeBlock(level, Vector3i(x, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 1, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 2, y, z), obsidian, owner);
    writeBlock(level, Vector3i(x + 3, y, z), obsidian, owner);
    return true;
}

std::optional<Vector3i> PortalBlock::findPortalInChunk(const LevelChunk &chunk, const Vector3i &origin,
                                                          int32_t minY, int32_t maxY) {
    std::optional<Vector3i> nearest;
    const int32_t baseX = chunk.getX() * 16;
    const int32_t baseZ = chunk.getZ() * 16;
    const int32_t firstX = std::max(origin.x - PORTAL_SEARCH_RADIUS, baseX);
    const int32_t lastX = std::min(origin.x + PORTAL_SEARCH_RADIUS, baseX + 15);
    const int32_t firstZ = std::max(origin.z - PORTAL_SEARCH_RADIUS, baseZ);
    const int32_t lastZ = std::min(origin.z + PORTAL_SEARCH_RADIUS, baseZ + 15);
    minY = std::max(minY, (int32_t) LevelChunk::MIN_Y);
    maxY = std::min(maxY, (int32_t) LevelChunk::MAX_Y);

    for (int32_t y = minY; y <= maxY;) {
        const int section = LevelChunk::subChunkIndexFor(y);
        const int32_t lastY = std::min(y | 15, maxY);
        if (chunk.getSubChunk(section).paletteMatches(SubChunk::PaletteQuery::NetherPortal, [](const BlockState &state) {
                return matches(state.mName);
            })) {
            for (int32_t x = firstX; x <= lastX; ++x) {
                for (int32_t z = firstZ; z <= lastZ; ++z) {
                    for (int32_t blockY = y; blockY <= lastY; ++blockY) {
                        if (!matches(chunk.getBlock(x & 15, blockY, z & 15).mName))
                            continue;
                        if (blockY > LevelChunk::MIN_Y && matches(chunk.getBlock(x & 15, blockY - 1, z & 15).mName))
                            continue;
                        const Vector3i portal(x, blockY, z);
                        if (!nearest || portalRank(origin, portal) < portalRank(origin, *nearest))
                            nearest = portal;
                    }
                }
            }
        }
        y = lastY + 1;
    }
    return nearest;
}

Vector3i PortalBlock::findLanding(Level &destination, const Vector3i &origin) {
    const bool toNether = destination.getDimensionType() == DimensionType::Nether;
    const int32_t x = origin.x;
    const int32_t z = origin.z;
    int32_t y = destination.getHeightAt(x, z);
    if (toNether)
        y = std::min(y, NETHER_ROOF_LIMIT);

    for (int32_t i = y; i > destination.getMinY() + 2; --i) {
        const std::string ground = identifierAt(destination, x, i - 1, z);

        const bool space = isAirAt(destination, x, i, z) && isAirAt(destination, x, i + 1, z)
                           && isAirAt(destination, x, i + 2, z) && isAirAt(destination, x, i + 3, z)
                           && isAirAt(destination, x, i + 4, z);

        if (!space || !BlockSupport::isSolid(BlockState(ground)))
            continue;

        if (VanillaBlocks::getAs<LavaBlock>(ground) != nullptr)
            continue;

        if (toNether) {
            if (ground == BEDROCK_IDENTIFIER)
                continue;
        } else if (VanillaBlocks::getAs<WaterBlock>(ground) != nullptr) {
            continue;
        }

        y = i;
        break;
    }

    const int32_t clamped = std::max(destination.getMinY(), std::min(destination.getMaxY(), y));
    return Vector3i(x, clamped + 1, z);
}
