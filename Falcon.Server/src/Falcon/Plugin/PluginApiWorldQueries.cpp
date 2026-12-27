#include "Falcon/Plugin/PluginServerApi.h"

#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/Binding/ScriptRaycast.h"
#include "Scripting/ScriptEngine.h"
#include "Scripting/ScriptStructureRegistry.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/Systems/StructureBlockSystem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/GameRules.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeChunkGenDataRegistry.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "World/Level/Structure/McStructure.h"
#include "World/Level/TickingAreaManager.h"
#include "World/Level/World.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    constexpr uint32_t MAX_DIFFICULTY = FALCON_DIFFICULTY_HARD;

    Vector3f toVector3f(const FalconVec3 &value) {
        return Vector3f((float) value.x, (float) value.y, (float) value.z);
    }

    GameRules &rulesOf(FalconLevel *handle) {
        return owner().getWorldOf(*level(handle)).getOverworld().getGameRules();
    }

    uint32_t levelGameRuleCount(FalconLevel *handle) {
        return (uint32_t) rulesOf(handle).getNames().size();
    }

    const char *levelGameRuleName(FalconLevel *handle, uint32_t index) {
        const std::vector<std::string> names = rulesOf(handle).getNames();
        return index < names.size() ? hold(names[index]) : nullptr;
    }

    const char *levelGameRule(FalconLevel *handle, const char *name) {
        const GameRules::Rule *rule = name == nullptr ? nullptr : rulesOf(handle).find(name);
        if (rule == nullptr)
            return nullptr;
        if (rule->mType == GameRuleData::Type::Bool)
            return rule->mBoolValue ? "true" : "false";
        return hold(std::to_string(rule->mIntValue));
    }

    int levelSetGameRule(FalconLevel *handle, const char *name, const char *value) {
        if (name == nullptr || value == nullptr)
            return 0;
        return owner().changeGameRule(owner().getWorldOf(*level(handle)), name, value) ? 1 : 0;
    }

    FalconDifficulty serverDifficulty() {
        return (FalconDifficulty) owner().getProperties().getDifficulty();
    }

    int serverSetDifficulty(FalconDifficulty difficulty) {
        if (difficulty > MAX_DIFFICULTY)
            return 0;
        owner().changeDifficulty((Difficulty) difficulty);
        return 1;
    }

    // biomes are known by name to the generator data, without the namespace the game shows
    const char *levelBiome(FalconLevel *handle, FalconBlockPos position) {
        Level &target = *level(handle);
        if (position.y < target.getMinY() || position.y > target.getMaxY())
            return nullptr;

        LevelChunk *chunk = target.peekChunkPtr(position.x >> 4, position.z >> 4);
        const int32_t id = chunk != nullptr ? (int32_t) chunk->getBiomeAt(position.x & 15, position.y, position.z & 15)
                                            : target.pickBiome(position.x, position.y, position.z);
        BiomeChunkGenDataRegistry::initialize();
        for (const std::string &name: BiomeChunkGenDataRegistry::getBiomeNames()) {
            if (BiomeChunkGenDataRegistry::getBiomeId(name) == id)
                return hold(name.find(':') == std::string::npos ? "minecraft:" + name : name);
        }
        return nullptr;
    }

    bool unitDirection(const FalconVec3 &direction, Vector3f &out) {
        const double length = std::sqrt(direction.x * direction.x + direction.y * direction.y
                                        + direction.z * direction.z);
        if (!std::isfinite(length) || length <= 0.0)
            return false;
        out = Vector3f((float) (direction.x / length), (float) (direction.y / length), (float) (direction.z / length));
        return true;
    }

    float rayLength(double maxDistance) {
        if (!std::isfinite(maxDistance) || maxDistance <= 0.0)
            return 0.0f;
        return (float) std::min(maxDistance, (double) ScriptRaycast::MAX_DISTANCE);
    }

    FalconBlockFace faceOf(const char *name) {
        static const char *const NAMES[] = {"Down", "Up", "North", "South", "West", "East"};
        for (uint32_t index = 0; index < 6; ++index) {
            if (std::strcmp(NAMES[index], name) == 0)
                return index;
        }
        return FALCON_FACE_UP;
    }

    int levelRaycastBlock(FalconLevel *handle, FalconVec3 origin, FalconVec3 direction, double maxDistance,
                          int includeLiquids, int includePassable, FalconBlockHit *out) {
        Vector3f unit;
        const float length = rayLength(maxDistance);
        if (out == nullptr || length <= 0.0f || !unitDirection(direction, unit))
            return 0;

        ScriptRaycast::BlockOptions options;
        options.mMaxDistance = length;
        options.mIncludeLiquids = includeLiquids != 0;
        options.mIncludePassable = includePassable != 0;
        ScriptRaycast::BlockHit hit;
        if (!ScriptRaycast::castBlocks(*level(handle), toVector3f(origin), unit, options, hit))
            return 0;

        out->block = FalconBlockPos{hit.mBlock.x, hit.mBlock.y, hit.mBlock.z};
        out->face = faceOf(hit.mFace);
        out->position = FalconVec3{(double) hit.mBlock.x + hit.mFaceLocation.x,
                                   (double) hit.mBlock.y + hit.mFaceLocation.y,
                                   (double) hit.mBlock.z + hit.mFaceLocation.z};
        out->distance = hit.mDistance;
        return 1;
    }

    // every live entity, spawned player and item on the ground of the level, as levelEntity lists them
    template<typename Visitor>
    void forEachEntity(const Level &target, Visitor &&visit) {
        for (auto &entry: owner().getActorMap()) {
            if (entry.second->isAlive() && entry.second->isIn(target))
                visit(static_cast<Actor &>(*entry.second));
        }
        for (auto &entry: owner().getPlayers()) {
            if (entry.second.isSpawned() && entry.second.isIn(target))
                visit(static_cast<Actor &>(entry.second));
        }
        for (const auto &item: owner().getItemEntities()) {
            if (!item->isRemoved() && item->isIn(target))
                visit(static_cast<Actor &>(*item));
        }
    }

    // blocks stop the ray, like an entity ray of scripts
    FalconEntity *levelRaycastEntity(FalconLevel *handle, FalconVec3 origin, FalconVec3 direction, double maxDistance,
                                     FalconEntity *except, double *distance) {
        Vector3f unit;
        float length = rayLength(maxDistance);
        if (length <= 0.0f || !unitDirection(direction, unit))
            return nullptr;

        Level &target = *level(handle);
        const Vector3f from = toVector3f(origin);
        ScriptRaycast::BlockOptions options;
        options.mMaxDistance = length;
        ScriptRaycast::BlockHit wall;
        if (ScriptRaycast::castBlocks(target, from, unit, options, wall))
            length = std::min(length, wall.mDistance);

        const Actor *skipped = except == nullptr ? nullptr : entity(except);
        Actor *nearest = nullptr;
        float best = 0.0f;
        forEachEntity(target, [&](Actor &candidate) {
            if (&candidate == skipped)
                return;
            const ActorSize size = ScriptRaycast::actorSize(candidate);
            const Vector3f &at = candidate.getPosition();
            const float half = size.mWidth / 2.0f;
            const float entered = ScriptRaycast::intersectBox(from, unit, Vector3f(at.x - half, at.y, at.z - half),
                                                              Vector3f(at.x + half, at.y + size.mHeight, at.z + half));
            if (entered < 0.0f || entered > length || (nearest != nullptr && entered >= best))
                return;
            nearest = &candidate;
            best = entered;
        });

        if (nearest != nullptr && distance != nullptr)
            *distance = best;
        return toHandle(nearest);
    }

    uint32_t levelEntitiesInBox(FalconLevel *handle, FalconVec3 from, FalconVec3 to, FalconEntity **entities,
                                uint32_t capacity) {
        const Vector3f low((float) std::min(from.x, to.x), (float) std::min(from.y, to.y),
                           (float) std::min(from.z, to.z));
        const Vector3f high((float) std::max(from.x, to.x), (float) std::max(from.y, to.y),
                            (float) std::max(from.z, to.z));
        uint32_t count = 0;
        forEachEntity(*level(handle), [&](Actor &candidate) {
            const ActorSize size = ScriptRaycast::actorSize(candidate);
            const Vector3f &at = candidate.getPosition();
            const float half = size.mWidth / 2.0f;
            if (at.x + half < low.x || at.x - half > high.x || at.y + size.mHeight < low.y || at.y > high.y
                || at.z + half < low.z || at.z - half > high.z)
                return;
            if (entities != nullptr && count < capacity)
                entities[count] = toHandle(&candidate);
            count++;
        });
        return count;
    }

    uint32_t levelCollisionBoxes(FalconLevel *handle, FalconVec3 from, FalconVec3 to, FalconBox *boxes,
                                 uint32_t capacity) {
        if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(from.z) || !std::isfinite(to.x)
            || !std::isfinite(to.y) || !std::isfinite(to.z))
            return 0;
        const AxisAlignedBB area((float) std::min(from.x, to.x), (float) std::min(from.y, to.y),
                                 (float) std::min(from.z, to.z), (float) std::max(from.x, to.x),
                                 (float) std::max(from.y, to.y), (float) std::max(from.z, to.z));
        const std::vector<AxisAlignedBB> found = level(handle)->getCollisionBoxes(area);
        for (uint32_t index = 0; boxes != nullptr && index < capacity && index < found.size(); ++index) {
            const AxisAlignedBB &box = found[index];
            boxes[index] = FalconBox{FalconVec3{box.mMinX, box.mMinY, box.mMinZ},
                                     FalconVec3{box.mMaxX, box.mMaxY, box.mMaxZ}};
        }
        return (uint32_t) found.size();
    }

    int levelImportStructure(FalconLevel *handle, const char *identifier, const uint8_t *data, uint32_t length,
                             int saveToWorld) {
        if (handle == nullptr || identifier == nullptr || !StructureBlockSystem::validName(identifier)
            || data == nullptr || length == 0 || length > 64u * 1024 * 1024)
            return 0;
        Level &target = *level(handle);
        auto &system = owner().getWorldOf(target).getStructureBlocks();
        if (system.find(owner(), target, identifier) != nullptr)
            return 0;
        auto structure = std::make_shared<McStructure>();
        if (!McStructure::parse(std::string(reinterpret_cast<const char *>(data), length), *structure))
            return 0;
        const auto size = structure->getSize();
        if (size.x <= 0 || size.x > McStructure::MAX_HORIZONTAL_SIZE || size.z <= 0
            || size.z > McStructure::MAX_HORIZONTAL_SIZE || size.y <= 0 || size.y > StructureBlockSystem::MAX_HEIGHT)
            return 0;
        return system.registry(owner(), target).store(identifier, std::move(structure), saveToWorld != 0) ? 1 : 0;
    }

    int levelDeleteStructure(FalconLevel *handle, const char *identifier) {
        if (handle == nullptr || identifier == nullptr || !ScriptStructureRegistry::isValidIdentifier(identifier))
            return 0;
        Level &target = *level(handle);
        auto &system = owner().getWorldOf(target).getStructureBlocks();
        return system.registry(owner(), target).remove(identifier) ? 1 : 0;
    }

    int levelPlaceStructure(FalconLevel *handle, const char *structure, FalconBlockPos position, uint32_t rotation,
                            FalconMirror mirror, int includeEntities, float integrity) {
        if (handle == nullptr || structure == nullptr || !ScriptStructureRegistry::isValidIdentifier(structure) || rotation > 3
            || mirror > FALCON_MIRROR_XZ || !(integrity >= 0.0f && integrity <= 1.0f))
            return 0;

        Level &target = *level(handle);
        auto found = owner().getWorldOf(target).getStructureBlocks().find(owner(), target, structure);
        if (found == nullptr)
            return 0;

        McStructure::PlaceOptions options;
        options.mRotation = (int32_t) rotation;
        options.mMirror = (McStructure::Mirror) mirror;
        options.mEntities = includeEntities != 0;
        options.mIntegrity = integrity;

        const Vector3i size = found->rotatedSize(options.mRotation);
        if (position.y < target.getMinY() || (int64_t) position.y + size.y - 1 > target.getMaxY()
            || position.x < -30000000 || (int64_t) position.x + size.x - 1 > 30000000
            || position.z < -30000000 || (int64_t) position.z + size.z - 1 > 30000000)
            return 0;

        found->place(owner(), target, Vector3i(position.x, position.y, position.z), options);
        return 1;
    }

    int levelAddTickingArea(FalconLevel *handle, const char *name, FalconBlockPos from, FalconBlockPos to,
                            int preload) {
        if (name == nullptr || *name == '\0')
            return 0;

        Level &target = *level(handle);
        World &world = owner().getWorldOf(target);
        TickingAreaManager &areas = world.getTickingAreas();
        TickingArea area = TickingArea::box(Vector3i(from.x, from.y, from.z), Vector3i(to.x, to.y, to.z));
        // the chunks the box touches, a partly covered one included
        const int64_t chunks = ((int64_t) (area.mMaxX >> 4) - (area.mMinX >> 4) + 1)
                               * ((int64_t) (area.mMaxZ >> 4) - (area.mMinZ >> 4) + 1);
        if (chunks > TickingAreaManager::MAX_CHUNKS || areas.getAreas().size() >= TickingAreaManager::MAX_AREAS
            || areas.hasName(name))
            return 0;

        area.mName = name;
        area.mDimension = target.getDimensionType();
        area.mPreload = preload != 0;
        areas.add(world, area);
        return 1;
    }

    int levelRemoveTickingArea(FalconLevel *handle, const char *name) {
        if (name == nullptr)
            return 0;

        Level &target = *level(handle);
        const DimensionType dimension = target.getDimensionType();
        World &world = owner().getWorldOf(target);
        const std::string wanted = name;
        const std::vector<TickingArea> removed = world.getTickingAreas().remove(world, [&](const TickingArea &area) {
            return area.mDimension == dimension && area.mName == wanted;
        });
        return removed.empty() ? 0 : 1;
    }

    std::vector<const TickingArea *> areasOf(FalconLevel *handle) {
        Level &target = *level(handle);
        std::vector<const TickingArea *> found;
        for (const TickingArea &area: owner().getWorldOf(target).getTickingAreas().getAreas()) {
            if (area.mDimension == target.getDimensionType())
                found.push_back(&area);
        }
        return found;
    }

    uint32_t levelTickingAreaCount(FalconLevel *handle) {
        return (uint32_t) areasOf(handle).size();
    }

    const char *levelTickingAreaName(FalconLevel *handle, uint32_t index) {
        const std::vector<const TickingArea *> areas = areasOf(handle);
        return index < areas.size() ? hold(areas[index]->mName) : nullptr;
    }
}

namespace {
    // StructureManager.createFromWorld: the identifier free, the region inside the world and small enough
    int structureSave(const char *identifier, FalconLevel *handle, FalconBlockPos from, FalconBlockPos to,
                      int includeEntities, int saveToWorld) {
        if (identifier == nullptr || handle == nullptr || !ScriptStructureRegistry::isValidIdentifier(identifier))
            return 0;
        Level &target = *level(handle);
        for (const FalconBlockPos &corner: {from, to}) {
            if (corner.y < target.getMinY() || corner.y > target.getMaxY()
                || !target.isChunkResident(corner.x >> 4, corner.z >> 4))
                return 0;
        }
        const int32_t height = target.getMaxY() - target.getMinY() + 1;
        if (std::llabs((int64_t) to.x - from.x) >= McStructure::MAX_HORIZONTAL_SIZE
            || std::llabs((int64_t) to.y - from.y) >= height
            || std::llabs((int64_t) to.z - from.z) >= McStructure::MAX_HORIZONTAL_SIZE)
            return 0;
        for (int32_t x = std::min(from.x, to.x) >> 4; x <= std::max(from.x, to.x) >> 4; ++x) {
            for (int32_t z = std::min(from.z, to.z) >> 4; z <= std::max(from.z, to.z) >> 4; ++z) {
                if (!target.isChunkResident(x, z))
                    return 0;
            }
        }

        auto &system = owner().getWorldOf(target).getStructureBlocks();
        const std::string id = ScriptStructureRegistry::normalize(identifier);
        if (system.find(owner(), target, id) != nullptr)
            return 0;
        auto structure = std::make_shared<McStructure>(McStructure::capture(
                owner(), target, Vector3i(from.x, from.y, from.z), Vector3i(to.x, to.y, to.z), true,
                includeEntities != 0));
        return system.registry(owner(), target).store(id, std::move(structure), saveToWorld != 0) ? 1 : 0;
    }

    int structureDelete(const char *identifier) {
        if (identifier == nullptr || !ScriptStructureRegistry::isValidIdentifier(identifier))
            return 0;
        return owner().getScriptEngine().structures().remove(ScriptStructureRegistry::normalize(identifier)) ? 1 : 0;
    }

    // taken by structureCount, read by structureId: the world ones come from the database
    std::vector<std::string> &structureList() {
        static std::vector<std::string> list;
        return list;
    }

    uint32_t structureCount() {
        const ScriptStructureRegistry &registry = owner().getScriptEngine().structures();
        std::vector<std::string> ids = registry.memoryIds();
        for (const std::vector<std::string> &more: {registry.worldIds(), registry.packIds()}) {
            for (const std::string &id: more) {
                if (std::find(ids.begin(), ids.end(), id) == ids.end())
                    ids.push_back(id);
            }
        }
        structureList() = std::move(ids);
        return (uint32_t) structureList().size();
    }

    const char *structureId(uint32_t index) {
        const std::vector<std::string> &list = structureList();
        return index < list.size() ? hold(list[index]) : nullptr;
    }

    uint32_t handOut(std::vector<ItemStack> &items, FalconItem **out, uint32_t capacity) {
        for (uint32_t index = 0; out != nullptr && index < capacity && index < items.size(); ++index)
            out[index] = copyOf(items[index]);
        return (uint32_t) items.size();
    }

    ItemStack toolOf(FalconItem *tool) {
        return tool == nullptr ? ItemStack::air() : valueOf(tool);
    }

    uint32_t lootFromTable(const char *table, FalconItem *tool, FalconItem **items, uint32_t capacity) {
        if (table == nullptr)
            return 0;
        std::string path(table);
        if (path.size() < 5 || path.compare(path.size() - 5, 5, ".json") != 0)
            path += ".json";
        const LootTable *found = LootTableRegistry::getInstance().get(path);
        if (found == nullptr)
            return 0;
        std::vector<ItemStack> rolled = LootItems::roll(owner(), *found, toolOf(tool));
        return handOut(rolled, items, capacity);
    }

    uint32_t lootFromBlock(FalconLevel *handle, FalconBlockPos position, FalconItem *tool, FalconItem **items,
                           uint32_t capacity) {
        if (handle == nullptr)
            return 0;
        Level &target = *level(handle);
        if (position.y < target.getMinY() || position.y > target.getMaxY()
            || !target.isChunkResident(position.x >> 4, position.z >> 4))
            return 0;
        const Vector3i at(position.x, position.y, position.z);
        std::vector<ItemStack> dropped;
        if (!LootItems::blockLoot(owner(), &target, at, target.getBlockState(at.x, at.y, at.z), toolOf(tool), dropped))
            return 0;
        return handOut(dropped, items, capacity);
    }

    uint32_t lootFromEntityType(const char *type, FalconItem *tool, FalconItem **items, uint32_t capacity) {
        if (type == nullptr || *type == '\0')
            return 0;
        std::string identifier(type);
        if (identifier.find(':') == std::string::npos)
            identifier = "minecraft:" + identifier;
        const LootTable *found = LootTableRegistry::getInstance().getForEntity(identifier);
        if (found == nullptr)
            return 0;
        std::vector<ItemStack> rolled = LootItems::roll(owner(), *found, toolOf(tool));
        return handOut(rolled, items, capacity);
    }
}

void PluginServerApi::fillWorldQueries(FalconServerApi &api) {
    api.structureSave = FALCON_API_GUARD(structureSave);
    api.structureDelete = FALCON_API_GUARD(structureDelete);
    api.structureCount = FALCON_API_GUARD(structureCount);
    api.structureId = FALCON_API_GUARD(structureId);
    api.lootFromTable = FALCON_API_GUARD(lootFromTable);
    api.lootFromBlock = FALCON_API_GUARD(lootFromBlock);
    api.lootFromEntityType = FALCON_API_GUARD(lootFromEntityType);
    api.levelGameRuleCount = FALCON_API_GUARD(levelGameRuleCount);
    api.levelGameRuleName = FALCON_API_GUARD(levelGameRuleName);
    api.levelGameRule = FALCON_API_GUARD(levelGameRule);
    api.levelSetGameRule = FALCON_API_GUARD(levelSetGameRule);
    api.serverDifficulty = FALCON_API_GUARD(serverDifficulty);
    api.serverSetDifficulty = FALCON_API_GUARD(serverSetDifficulty);
    api.levelBiome = FALCON_API_GUARD(levelBiome);
    api.levelRaycastBlock = FALCON_API_GUARD(levelRaycastBlock);
    api.levelRaycastEntity = FALCON_API_GUARD(levelRaycastEntity);
    api.levelEntitiesInBox = FALCON_API_GUARD(levelEntitiesInBox);
    api.levelCollisionBoxes = FALCON_API_GUARD(levelCollisionBoxes);
    api.levelImportStructure = FALCON_API_GUARD(levelImportStructure);
    api.levelDeleteStructure = FALCON_API_GUARD(levelDeleteStructure);
    api.levelPlaceStructure = FALCON_API_GUARD(levelPlaceStructure);
    api.levelAddTickingArea = FALCON_API_GUARD(levelAddTickingArea);
    api.levelRemoveTickingArea = FALCON_API_GUARD(levelRemoveTickingArea);
    api.levelTickingAreaCount = FALCON_API_GUARD(levelTickingAreaCount);
    api.levelTickingAreaName = FALCON_API_GUARD(levelTickingAreaName);
}
