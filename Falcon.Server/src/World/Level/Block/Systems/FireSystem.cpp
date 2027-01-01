#include "World/Level/Block/Systems/FireSystem.h"

#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/ServerActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/BlockSupport.h"
#include "World/Level/Block/FireBlock.h"
#include "World/Level/Block/SlabBlock.h"
#include "World/Level/Block/TntBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Level.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Block/ObsidianBlock.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/ScriptEngine.h"
#include "Server/PropertiesSettings.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Level/Block/BlockIdentifier.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/World.h"
#include "Core/Event/EventBus.h"
#include "Server/PlayerAccess.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
    struct ScheduledPosition {
        int32_t x;
        int32_t y;
        int32_t z;
    };

    struct FireSchedule {
        int64_t mTick = 0;
        std::unordered_map<int64_t, int64_t> mScheduled;
        std::map<int64_t, std::vector<ScheduledPosition>> mBuckets;
    };

    std::unordered_map<const Level *, FireSchedule> gSchedules;

    FireSchedule &scheduleOf(Level &level) {
        return gSchedules[&level];
    }

    const char *UNBURNABLE_BLOCKS[] = {"minecraft:crimson_button",
                                       "minecraft:crimson_door",
                                       "minecraft:crimson_double_slab",
                                       "minecraft:crimson_fence",
                                       "minecraft:crimson_fence_gate",
                                       "minecraft:crimson_planks",
                                       "minecraft:crimson_pressure_plate",
                                       "minecraft:crimson_slab",
                                       "minecraft:crimson_stairs",
                                       "minecraft:crimson_trapdoor",
                                       "minecraft:crimson_wall_sign",
                                       "minecraft:warped_button",
                                       "minecraft:warped_door",
                                       "minecraft:warped_double_slab",
                                       "minecraft:warped_fence",
                                       "minecraft:warped_fence_gate",
                                       "minecraft:warped_planks",
                                       "minecraft:warped_pressure_plate",
                                       "minecraft:warped_slab",
                                       "minecraft:warped_stairs",
                                       "minecraft:warped_trapdoor"};

    const int NEIGHBOUR_BOUND_HORIZONTAL = 300;
    const int NEIGHBOUR_BOUND_VERTICAL = 250;
    const int HUMID_BOUND_PENALTY = 50;
    const float HUMID_SPREAD_FACTOR = 0.5f;
    const int SPREAD_BASE_CHANCE = 100;
    const int SPREAD_HEIGHT_PENALTY = 100;
    const int SPREAD_CHANCE_BONUS = 40;
    const int SPREAD_DIFFICULTY_FACTOR = 7;
    const int SPREAD_AGE_OFFSET = 30;
    const int MAX_EXTRA_DELAY = 10;
    const int SUPPORTED_FADE_AGE = 3;

    std::mt19937 &fireRandom() {
        static std::mt19937 generator{std::random_device{}()};
        return generator;
    }

    int nextInt(int bound) {
        if (bound <= 1)
            return 0;

        std::uniform_int_distribution<int> distribution(0, bound - 1);
        return distribution(fireRandom());
    }

    float nextFloat() {
        return std::uniform_real_distribution<float>(0.0f, 1.0f)(fireRandom());
    }

    using BlockIdentifier::endsWith;

    bool isChunkReady(Level &level, const Vector3i &position) {
        if (position.y < level.getMinY() || position.y > level.getMaxY())
            return false;

        return level.isChunkResident(position.x >> 4, position.z >> 4);
    }

    BlockState stateAt(Level &level, const Vector3i &position) {
        if (!isChunkReady(level, position))
            return BlockState(BlockNames::AIR);

        return level.getBlockState(position.x, position.y, position.z);
    }

    int stateInt(const BlockState &state, const std::string &key, int fallback) {
        const Tag *tag = state.mStates.get(key);
        if (tag == nullptr || tag->getType() != Tag::Type::Int)
            return fallback;

        return tag->asInt();
    }

    Vector3i relative(const Vector3i &position, int dx, int dy, int dz) {
        return Vector3i(position.x + dx, position.y + dy, position.z + dz);
    }

    bool isTopFacingSurfaceSolid(const BlockState &state) {
        const std::string &identifier = state.mName;

        if (endsWith(identifier, "_stairs"))
            return false;

        if (VanillaBlocks::getAs<SlabBlock>(identifier) != nullptr)
            return SlabBlock::isTopSlab(state);

        if (identifier == "minecraft:snow_layer")
            return false;

        if (endsWith(identifier, "_fence_gate") || endsWith(identifier, "trapdoor"))
            return false;

        if (identifier == "minecraft:moss_carpet" || identifier == "minecraft:azalea")
            return false;

        return BlockSupport::isSolid(state);
    }

    // the bedrock of the end's pillars and portal says it in its state
    bool burnsForever(const BlockState &state) {
        return state.mName == "minecraft:netherrack" || state.mName == "minecraft:magma"
               || state.mStates.getByte("infiniburn_bit", 0) != 0;
    }

    bool seesSky(Level &level, const Vector3i &position) {
        return level.getHeightAt(position.x, position.z) <= position.y;
    }

    bool canNeighbourBurn(Level &level, const Vector3i &position) {
        static const int OFFSETS[6][3] = {{0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}, {-1, 0, 0}, {1, 0, 0}};

        for (const auto &offset: OFFSETS) {
            const Vector3i side = relative(position, offset[0], offset[1], offset[2]);
            if (FireSystem::getBurnChance(stateAt(level, side).mName) > 0)
                return true;
        }

        return false;
    }

    bool isFireTickEnabled(ServerNetworkHandler &owner, const Level &level) {
        return owner.getWorldOf(level).getOverworld().getGameRules().getBool("dofiretick");
    }

    void extinguish(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
        const BlockState previous = stateAt(level, position);
        level.setBlock(position, BlockState(BlockNames::AIR), false);
        level.onBlockBroken(position, previous);
    }

    void setFire(ServerNetworkHandler &owner, Level &level, const Vector3i &position, const std::string &identifier,
                 int age) {
        Tag states = Tag::ofCompound();
        states.putInt("age", std::clamp(age, 0, FireSystem::MAX_AGE));

        const BlockState placed(identifier, states);
        level.setBlock(position, placed, false);
        level.onBlockPlaced(position, placed);
    }

    // the block or a horizontal neighbour is open to a rainy sky
    bool isRainedOn(Level &level, const Vector3i &position) {
        if (!level.hasSkyLight() || !level.isRaining() || !isChunkReady(level, position)
            || !level.canRainAt(position.x, position.z))
            return false;

        return seesSky(level, position) || seesSky(level, relative(position, 1, 0, 0))
               || seesSky(level, relative(position, -1, 0, 0)) || seesSky(level, relative(position, 0, 0, 1))
               || seesSky(level, relative(position, 0, 0, -1));
    }

    bool checkRain(ServerNetworkHandler &owner, Level &level, const Vector3i &position) {
        if (burnsForever(stateAt(level, relative(position, 0, -1, 0))) || !isRainedOn(level, position))
            return false;

        extinguish(owner, level, position);
        return true;
    }

    int chanceOfNeighboursEncouragingFire(Level &level, const Vector3i &position) {
        if (stateAt(level, position).mName != BlockNames::AIR)
            return 0;

        int chance = 0;
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, 1, 0, 0)).mName));
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, -1, 0, 0)).mName));
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, 0, -1, 0)).mName));
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, 0, 1, 0)).mName));
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, 0, 0, 1)).mName));
        chance = std::max(chance, FireSystem::getBurnChance(stateAt(level, relative(position, 0, 0, -1)).mName));
        return chance;
    }

    bool allowFire(Level &level, EventSignal<FireBeforeEvent> &signal, const Vector3i &position,
                   const Vector3i &source) {
        if (level.isSpawnProtected(position))
            return false;
        if (!signal.hasSubscribers())
            return true;

        const BlockState block = stateAt(level, position);
        FireBeforeEvent event(level, position, block, source);
        signal.emit(event);
        return !event.isCancelled();
    }

    void tryToCatchBlockOnFire(ServerNetworkHandler &owner, Level &level, const Vector3i &position, int bound, int age,
                               const Vector3i &source) {
        const BlockState state = stateAt(level, position);
        const int burnAbility = FireSystem::getBurnAbility(state.mName);

        if (nextInt(bound) >= burnAbility || level.isSpawnProtected(position, state))
            return;

        if (!allowFire(level, owner.getEventBus().before().mBlockBurn, position, source))
            return;

        if (VanillaBlocks::getAs<TntBlock>(state.mName) != nullptr) {
            if (level.getGameRules().getBool("tntexplodes"))
                TntBlock::prime(owner, level, position, PrimedTntActor::DEFAULT_FUSE);
            return;
        }

        // replaced by fire (likelier while the source is young) or destroyed
        const bool catches = nextInt(age + 10) < 5 && !isRainedOn(level, position);
        extinguish(owner, level, position);
        if (!catches || !canNeighbourBurn(level, position))
            return;
        setFire(owner, level, position, "minecraft:fire", std::min(age + nextInt(5) / 4, FireSystem::MAX_AGE));
        FireSystem::scheduleUpdate(level, position, FireSystem::TICK_RATE + nextInt(MAX_EXTRA_DELAY));
    }

    // every player and actor each tick: peek, no state copy
    bool isFireAt(Level &level, const Vector3i &position) {
        const BlockState *state = level.peekBlockPtr(position.x, position.y, position.z);
        // nearly every actor stands in air: no name to look up
        return state != nullptr && state->mName != BlockNames::AIR && FireSystem::matches(state->mName);
    }

    void touchPlayer(ServerNetworkHandler &owner, Level &level, ServerPlayer &player) {
        if (!player.isSpawned() || player.isDead() || !player.isIn(level))
            return;

        const int32_t gameType = player.getGameType();
        if (gameType == (int32_t) GameType::Creative || gameType == (int32_t) GameType::Spectator)
            return;

        if (player.hasEffect(MobEffectId::FireResistance))
            return;

        const Vector3f position = player.getPosition();
        const Vector3i block((int32_t) std::floor(position.x), (int32_t) std::floor(position.y),
                             (int32_t) std::floor(position.z));

        if (!isFireAt(level, block))
            return;

        owner.hurtActor(player, FireSystem::CONTACT_DAMAGE, "death.attack.inFire", block);

        if (player.getFireTicks() < FireSystem::COMBUST_TICKS) {
            const int32_t duration = owner.allowCombustion(player, FireSystem::COMBUST_TICKS, nullptr, block);
            if (duration > player.getFireTicks())
                player.setFireTicks(duration);
        }
    }
}

bool FireSystem::matches(const std::string &identifier) {
    return VanillaBlocks::getAs<FireBlock>(identifier) != nullptr;
}

int FireSystem::getBurnChance(const std::string &identifier) {
    if (!canBeIgnitedAgainst(identifier))
        return UNBURNABLE;

    const BlockData *data = BlockDataTable::find(identifier.c_str());
    return data == nullptr ? 0 : (int) data->mBurnChance;
}

int FireSystem::getBurnAbility(const std::string &identifier) {
    const BlockData *data = BlockDataTable::find(identifier.c_str());
    return data == nullptr ? 0 : (int) data->mBurnAbility;
}

bool FireSystem::canBeIgnitedAgainst(const std::string &identifier) {
    if (!identifier.starts_with("minecraft:crimson_") && !identifier.starts_with("minecraft:warped_"))
        return identifier != "minecraft:ice";

    for (const char *unburnable: UNBURNABLE_BLOCKS) {
        if (identifier == unburnable)
            return false;
    }

    return true;
}

bool FireSystem::canSurviveAt(Level &level, const Vector3i &position) {
    return isTopFacingSurfaceSolid(stateAt(level, relative(position, 0, -1, 0))) || canNeighbourBurn(level, position);
}

bool FireSystem::ignite(ServerNetworkHandler &owner, Level &level, const Vector3i &position, bool canLightPortal,
                        ServerPlayer *igniter) {
    if ((!igniter || !PlayerAccess::ignoresSpawnProtection(owner, *igniter)) && level.isSpawnProtected(position))
        return false;

    if (!isChunkReady(level, position))
        return false;

    if (stateAt(level, position).mName != BlockNames::AIR)
        return false;

    if (canLightPortal && ObsidianBlock::tryLightPortal(level, position, &owner, igniter)) {
        owner.getScriptEngine().onPortalActivate(level, position, igniter);
        return true;
    }

    if (!canSurviveAt(level, position))
        return false;

    const std::string below = stateAt(level, relative(position, 0, -1, 0)).mName;
    const bool soul = below == "minecraft:soul_sand" || below == "minecraft:soul_soil";

    setFire(owner, level, position, soul ? "minecraft:soul_fire" : "minecraft:fire", 0);
    scheduleUpdate(level, position, TICK_RATE + nextInt(MAX_EXTRA_DELAY));
    return true;
}

void FireSystem::igniteFromLightning(ServerNetworkHandler &owner, Level &level, const Vector3i &strike) {
    if (owner.getProperties().getDifficulty() < Difficulty::Normal || !isFireTickEnabled(owner, level))
        return;

    const auto tryIgnite = [&](const Vector3i &at) {
        if (!isChunkReady(level, at) || level.isSpawnProtected(at) || stateAt(level, at).mName != BlockNames::AIR)
            return;
        const BlockState *extra = level.peekBlockPtr(at.x, at.y, at.z, 1);
        if ((extra && extra->mName != BlockNames::AIR) || !canSurviveAt(level, at))
            return;
        if (allowFire(level, owner.getEventBus().before().mFireSpread, at, strike))
            ignite(owner, level, at);
    };

    tryIgnite(strike);
    for (int attempt = 0; attempt < 4; ++attempt)
        tryIgnite(relative(strike, nextInt(3) - 1, nextInt(3) - 1, nextInt(3) - 1));
}

void FireSystem::onNormalUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                const BlockState &state) {
    if (level.isSpawnProtected(position))
        return;
    if (!matches(state.mName))
        return;

    const std::string below = stateAt(level, relative(position, 0, -1, 0)).mName;

    if (state.mName == "minecraft:fire" && (below == "minecraft:soul_sand" || below == "minecraft:soul_soil")) {
        setFire(owner, level, position, "minecraft:soul_fire", stateInt(state, "age", 0));
        return;
    }

    if (!canSurviveAt(level, position)) {
        extinguish(owner, level, position);
        return;
    }
    // soul fire only goes out with its ground: it does not age, spread or mind the rain
    if (state.mName == "minecraft:soul_fire")
        return;

    if (isFireTickEnabled(owner, level)
        && scheduleOf(level).mScheduled.count(RedstoneSystem::packPosition(position)) == 0)
        scheduleUpdate(level, position, TICK_RATE);

    checkRain(owner, level, position);
}

void FireSystem::onScheduledUpdate(ServerNetworkHandler &owner, Level &level, const Vector3i &position,
                                   const BlockState &state) {
    if (level.isSpawnProtected(position))
        return;
    if (!matches(state.mName) || !isFireTickEnabled(owner, level))
        return;

    if (!canSurviveAt(level, position)) {
        extinguish(owner, level, position);
        return;
    }
    if (state.mName == "minecraft:soul_fire")
        return;

    if (checkRain(owner, level, position))
        return;

    const Vector3i below = relative(position, 0, -1, 0);
    const BlockState belowState = stateAt(level, below);
    const bool forever = burnsForever(belowState);
    int age = stateInt(state, "age", 0);

    if (!forever && age < MAX_AGE) {
        const int older = std::min(age + nextInt(3) / 2, MAX_AGE);
        if (older != age)
            setFire(owner, level, position, state.mName, older);
        age = older;
    }

    scheduleUpdate(level, position, TICK_RATE + nextInt(MAX_EXTRA_DELAY));

    // nothing flammable around: lingers a few ages on solid ground, out at once without a floor
    if (!forever && !canNeighbourBurn(level, position)) {
        if (!isTopFacingSurfaceSolid(belowState) || age > SUPPORTED_FADE_AGE)
            extinguish(owner, level, position);
        return;
    }

    if (!forever && getBurnAbility(belowState.mName) == 0 && age == MAX_AGE && nextInt(4) == 0) {
        extinguish(owner, level, position);
        return;
    }

    // everything burns faster where the air is humid, and jumps half as well
    const bool humid = level.isHumidAt(position.x, position.z);
    const int horizontal = NEIGHBOUR_BOUND_HORIZONTAL - (humid ? HUMID_BOUND_PENALTY : 0);
    const int vertical = NEIGHBOUR_BOUND_VERTICAL - (humid ? HUMID_BOUND_PENALTY : 0);
    tryToCatchBlockOnFire(owner, level, relative(position, 1, 0, 0), horizontal, age, position);
    tryToCatchBlockOnFire(owner, level, relative(position, -1, 0, 0), horizontal, age, position);
    tryToCatchBlockOnFire(owner, level, below, vertical, age, position);
    tryToCatchBlockOnFire(owner, level, relative(position, 0, 1, 0), vertical, age, position);
    tryToCatchBlockOnFire(owner, level, relative(position, 0, 0, -1), horizontal, age, position);
    tryToCatchBlockOnFire(owner, level, relative(position, 0, 0, 1), horizontal, age, position);

    // jumps into air next to flammables, 3x3 from one below to four above; less likely per level above
    // the first and with age, more with difficulty
    const int difficulty = (int) owner.getProperties().getDifficulty();

    for (int32_t x = position.x - 1; x <= position.x + 1; ++x) {
        for (int32_t z = position.z - 1; z <= position.z + 1; ++z) {
            for (int32_t y = position.y - 1; y <= position.y + 4; ++y) {
                if (x == position.x && y == position.y && z == position.z)
                    continue;

                int bound = SPREAD_BASE_CHANCE;
                if (y > position.y + 1)
                    bound += (y - (position.y + 1)) * SPREAD_HEIGHT_PENALTY;

                const Vector3i target(x, y, z);
                const int chance = chanceOfNeighboursEncouragingFire(level, target);
                if (chance <= 0)
                    continue;

                const float odds = (float) (chance + SPREAD_CHANCE_BONUS + difficulty * SPREAD_DIFFICULTY_FACTOR)
                                   / (float) (age + SPREAD_AGE_OFFSET) * (humid ? HUMID_SPREAD_FACTOR : 1.0f);
                if (odds < (float) bound * nextFloat() || isRainedOn(level, target))
                    continue;

                if (!allowFire(level, owner.getEventBus().before().mFireSpread, target, position))
                    continue;

                setFire(owner, level, target, "minecraft:fire", age);
                scheduleUpdate(level, target, TICK_RATE + nextInt(MAX_EXTRA_DELAY));
            }
        }
    }
}

void FireSystem::touchActor(ServerNetworkHandler &owner, ServerActor &actor, const Vector3i &position, float damage) {
    if (actor.isDead() || actor.isProjectile() || actor.hasEffect(MobEffectId::FireResistance))
        return;

    owner.hurtActor(actor, damage, "death.attack.inFire", position);

    if (actor.getFireTicks() < COMBUST_TICKS) {
        const int32_t duration = owner.allowCombustion(actor, COMBUST_TICKS, nullptr, position);
        if (duration > actor.getFireTicks()) {
            actor.setFireTicks(duration);
            owner.syncActorFlags(actor);
        }
    }
}

void FireSystem::scheduleUpdate(Level &level, const Vector3i &position, int64_t delay) {
    if (delay < 1)
        delay = 1;

    FireSchedule &schedule = scheduleOf(level);
    const int64_t key = RedstoneSystem::packPosition(position);
    const int64_t target = schedule.mTick + delay;

    const auto it = schedule.mScheduled.find(key);
    if (it != schedule.mScheduled.end() && it->second <= target)
        return;

    schedule.mScheduled[key] = target;

    ScheduledPosition entry;
    entry.x = position.x;
    entry.y = position.y;
    entry.z = position.z;
    schedule.mBuckets[target].push_back(entry);
}

void FireSystem::tick(ServerNetworkHandler &owner, Level &level) {
    FireSchedule &schedule = scheduleOf(level);
    ++schedule.mTick;

    // copied out first: updates reschedule into the buckets being walked; stale entries skipped against
    // mScheduled
    std::vector<ScheduledPosition> due;

    while (!schedule.mBuckets.empty()) {
        const auto it = schedule.mBuckets.begin();
        if (it->first > schedule.mTick)
            break;

        for (const ScheduledPosition &entry: it->second)
            due.push_back(entry);

        schedule.mBuckets.erase(it);
    }

    for (const ScheduledPosition &entry: due) {
        const Vector3i position(entry.x, entry.y, entry.z);
        const int64_t key = RedstoneSystem::packPosition(position);

        const auto scheduledIt = schedule.mScheduled.find(key);
        if (scheduledIt == schedule.mScheduled.end() || scheduledIt->second > schedule.mTick)
            continue;

        schedule.mScheduled.erase(scheduledIt);
        onScheduledUpdate(owner, level, position, stateAt(level, position));
    }

    for (auto &entry: owner.getPlayers())
        touchPlayer(owner, level, entry.second);
}

void FireSystem::forgetLevel(const Level &level) {
    gSchedules.erase(&level);
}
