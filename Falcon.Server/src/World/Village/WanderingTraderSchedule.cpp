#include "World/Village/WanderingTraderSchedule.h"

#include "Core/Math/Vector3f.h"
#include "Core/Math/Vector3i.h"
#include "Core/NBT/Tag.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockShape.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Level.h"
#include "World/Village/VillageManager.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <vector>

namespace {
    const char *const TRADER = "minecraft:wandering_trader";
    const char *const SCHEDULED_EVENT = "minecraft:scheduled";
    // the game's own record in the world database
    const char *const STORAGE_KEY = "schedulerWT";
    const char *const TAG_NEXT_CHECK = "nextWTSpawnCheckTick";
    const char *const TAG_SPAWNING = "isSpawningWT";
    const char *const TAG_DAYS = "daysSinceLastWTSpawn";
    const char *const TAG_TRADER = "existingWT";

    const int64_t CHECK_INTERVAL = 24000;
    // by days without a trader
    const float SPAWN_CHANCES[] = {0.0f, 0.25f, 0.5f, 0.75f};
    const int32_t LAST_CHANCE = 3;
    const int32_t VILLAGE_RADIUS = 24;
    const int32_t BELL_ATTEMPTS = 10;
    const int32_t WILD_ATTEMPTS = 10;
    const float WILD_DISTANCE = 24.0f;
    const float WILD_CHANCE = 0.0001f;
    // the old trader stays while a player is that close to it
    const float SEEN_RANGE_SQUARED = 24.0f * 24.0f;
    const float FULL_TURN = 6.2831853f;

    std::mt19937 &traderRandom() {
        static std::mt19937 generator(std::random_device{}());
        return generator;
    }

    float roll() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(traderRandom());
    }

    // on the ground of the column at that distance, with room for the trader
    std::optional<Vector3f> placeAround(Level &level, const Vector3f &center, float distance) {
        const float angle = roll() * FULL_TURN;
        const int32_t x = (int32_t) std::floor(center.x) + (int32_t) std::floor(std::cos(angle) * distance);
        const int32_t z = (int32_t) std::floor(center.z) + (int32_t) std::floor(std::sin(angle) * distance);
        if (level.peekBlockPtr(x, level.getMinY(), z) == nullptr)
            return std::nullopt;

        const int32_t y = level.getAboveTopSolidBlock(x, level.getMaxY(), z);
        const BlockState *ground = level.peekBlockPtr(x, y - 1, z);
        const BlockState *body = level.peekBlockPtr(x, y, z);
        const BlockState *head = level.peekBlockPtr(x, y + 1, z);
        if (ground == nullptr || body == nullptr || head == nullptr || !BlockShape::hasCollision(*ground)
            || BlockShape::hasCollision(*body) || BlockShape::hasCollision(*head)
            || body->mName == "minecraft:water" || body->mName == "minecraft:lava")
            return std::nullopt;
        return Vector3f((float) x + 0.5f, (float) y, (float) z + 0.5f);
    }
}

void WanderingTraderSchedule::tick(ServerNetworkHandler &owner, Level &level) {
    if (level.getDimensionType() != DimensionType::Overworld || !level.getGameRules().getBool("domobspawning"))
        return;
    if (!mLoaded)
        _load(level);

    const int64_t now = level.getWorldTick();
    if (!mSpawning && now >= mNextCheckTick) {
        mNextCheckTick = now + CHECK_INTERVAL;
        mSpawning = roll() < SPAWN_CHANCES[std::min(mDaysSinceLastSpawn, LAST_CHANCE)];
        mDaysSinceLastSpawn = mSpawning ? 0 : mDaysSinceLastSpawn + 1;
        _save(level);
    }
    if (!mSpawning)
        return;

    std::vector<const ServerPlayer *> players;
    for (const auto &entry: owner.getPlayers()) {
        const ServerPlayer &player = entry.second;
        if (player.isSpawned() && !player.isDead() && player.isIn(level))
            players.push_back(&player);
    }
    if (players.empty())
        return;
    const ServerPlayer &player =
            *players[std::uniform_int_distribution<size_t>(0, players.size() - 1)(traderRandom())];

    auto *previous = mTraderId == NO_TRADER ? nullptr : dynamic_cast<MobActor *>(owner.getActor(mTraderId));
    if (previous != nullptr
        && std::any_of(players.begin(), players.end(), [previous](const ServerPlayer *seen) {
               return previous->distanceSquaredTo(*seen) <= SEEN_RANGE_SQUARED;
           }))
        return;

    const std::optional<Vector3f> place = _findPlace(level, player);
    if (!place)
        return;

    ServerActor *trader = owner.spawnActor(level, TRADER, *place, nullptr, SCHEDULED_EVENT);
    if (trader == nullptr)
        return;
    if (previous != nullptr)
        previous->despawn();
    mTraderId = trader->getUniqueId();
    mSpawning = false;
    _save(level);
}

std::optional<Vector3f> WanderingTraderSchedule::_findPlace(Level &level, const ServerPlayer &player) {
    const Vector3f &position = player.getPosition();
    const Vector3i block((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                         (int32_t) std::floor(position.z));
    const std::shared_ptr<Village> village = level.getVillageManager().getClosestVillage(block, VILLAGE_RADIUS);
    if (village != nullptr) {
        const std::vector<std::shared_ptr<PoiInstance>> points = village->getPois();
        const auto bell = std::find_if(points.begin(), points.end(), [](const auto &point) {
            return point != nullptr && point->mType == PoiType::MeetingArea;
        });
        if (bell != points.end()) {
            const Vector3i &at = (*bell)->mPosition;
            const Vector3f center((float) at.x, (float) at.y, (float) at.z);
            for (int32_t attempt = 0; attempt < BELL_ATTEMPTS; ++attempt) {
                const float distance = (float) std::uniform_int_distribution<int32_t>(1, 2)(traderRandom());
                if (const std::optional<Vector3f> place = placeAround(level, center, distance))
                    return place;
            }
        }
    }

    if (roll() >= WILD_CHANCE)
        return std::nullopt;
    for (int32_t attempt = 0; attempt < WILD_ATTEMPTS; ++attempt) {
        if (const std::optional<Vector3f> place = placeAround(level, position, WILD_DISTANCE))
            return place;
    }
    return std::nullopt;
}

void WanderingTraderSchedule::_load(Level &level) {
    mLoaded = true;
    Tag saved;
    if (!level.loadSavedData(STORAGE_KEY, saved, false) || !saved.isCompound())
        return;
    mNextCheckTick = saved.getLong(TAG_NEXT_CHECK, 0);
    mSpawning = saved.getByte(TAG_SPAWNING, 0) != 0;
    mDaysSinceLastSpawn = std::max(0, saved.getInt(TAG_DAYS, 0));
    mTraderId = saved.getLong(TAG_TRADER, NO_TRADER);
}

void WanderingTraderSchedule::_save(Level &level) const {
    Tag saved = Tag::ofCompound();
    saved.putLong(TAG_NEXT_CHECK, mNextCheckTick);
    saved.putByte(TAG_SPAWNING, mSpawning ? 1 : 0);
    saved.putInt(TAG_DAYS, mDaysSinceLastSpawn);
    saved.putLong(TAG_TRADER, mTraderId);
    level.saveSavedData(STORAGE_KEY, saved, false);
}
