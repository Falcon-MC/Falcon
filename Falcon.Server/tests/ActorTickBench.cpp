// times the actor tick: each step of the ecs migration is measured against dev with it
//
// usage: FalconActorTickBench [mobs|players|all] [--ticks n] [--warmup n] [--mobs n] [--players n]
//   mobs: mixed mobs (500 by default) on a stone floor of loaded chunks, the actor pass alone
//   players: simulated players (50 by default) walking squares, their input and movement then the actor pass
//   prints milliseconds per tick, mean and 95th percentile, over the ticks after the warm-up

#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Player/SimulatedPlayerController.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>

// a test server does not listen, so its tick returns at once: the passes are run by hand, in the tick's order
class ServerTickProbe {
public:
    static void advance(ServerNetworkHandler &owner) {
        ++owner.mCurrentTick;
    }

    static void tickPlayers(ServerNetworkHandler &owner) {
        owner.mPlayerMovementCatchup.clear();
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.isSimulated())
                owner._tickSimulatedPlayer(entry.second);
            owner._tickPlayer(entry.second);
        }
    }

    static void catchUp(ServerNetworkHandler &owner) {
        if (!owner.mPlayerMovementCatchup.empty())
            owner._tickPlayerMovementCatchup();
    }
};

namespace {
    using Clock = std::chrono::steady_clock;

    // none of them burns in daylight, hunts the others or leaves the floor on its own: the count holds
    const char *const MOB_TYPES[] = {"minecraft:cow",     "minecraft:pig",    "minecraft:sheep",
                                     "minecraft:chicken", "minecraft:rabbit", "minecraft:horse",
                                     "minecraft:villager_v2", "minecraft:creeper", "minecraft:spider",
                                     "minecraft:zombie_pigman"};

    // the floor covers chunks -4 to 3 on both axes, loaded chunks reach two further
    constexpr int32_t AREA_CHUNKS = 4;
    constexpr int32_t MARGIN_CHUNKS = 2;
    constexpr int32_t FLOOR_Y = 63;
    constexpr int32_t SQUARE_SIDE_TICKS = 40;

    struct Options {
        std::string mScenario = "all";
        int32_t mTicks = 600;
        int32_t mWarmup = 100;
        int32_t mMobs = 500;
        int32_t mPlayers = 50;
    };

    struct Stats {
        double mMean = 0.0;
        double mP95 = 0.0;
    };

    Stats summarize(std::vector<double> samples) {
        Stats stats;
        if (samples.empty())
            return stats;
        double total = 0.0;
        for (double sample: samples)
            total += sample;
        stats.mMean = total / (double) samples.size();
        std::sort(samples.begin(), samples.end());
        const size_t rank = (size_t) std::ceil(0.95 * (double) samples.size());
        stats.mP95 = samples[std::max<size_t>(rank, 1) - 1];
        return stats;
    }

    double millisecondsSince(Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    }

    Level &prepareFloor(ServerNetworkHandler &owner) {
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        const int32_t low = -AREA_CHUNKS - MARGIN_CHUNKS;
        const int32_t high = AREA_CHUNKS + MARGIN_CHUNKS;
        for (int32_t chunkX = low; chunkX < high; chunkX++) {
            for (int32_t chunkZ = low; chunkZ < high; chunkZ++) {
                // the opened world has generated its spawn chunk, and an existing chunk wins the insert
                level.dropChunk(chunkX, chunkZ);
                level.insertChunk(LevelChunk(chunkX, chunkZ)).setPopulated(true);
            }
        }
        const BlockState stone("minecraft:stone");
        const int32_t edge = (AREA_CHUNKS + 1) * 16;
        for (int32_t x = -edge; x < edge; x++) {
            for (int32_t z = -edge; z < edge; z++)
                level.setBlockState(x, FLOOR_Y, z, stone);
        }
        return level;
    }

    // `count` points on a square grid centred on the origin, inside the floor
    std::vector<Vector3f> grid(int32_t count, float spacing) {
        std::vector<Vector3f> points;
        const int32_t side = std::max(1, (int32_t) std::ceil(std::sqrt((double) count)));
        const float start = -spacing * (float) (side - 1) * 0.5f;
        for (int32_t index = 0; index < count; index++) {
            const float x = start + spacing * (float) (index % side);
            const float z = start + spacing * (float) (index / side);
            points.emplace_back(std::floor(x) + 0.5f, (float) FLOOR_Y + 1.0f, std::floor(z) + 0.5f);
        }
        return points;
    }

    void report(const char *scenario, const char *part, const std::vector<double> &samples) {
        const Stats stats = summarize(samples);
        std::printf("%-8s %-8s mean %8.3f ms  p95 %8.3f ms\n", scenario, part, stats.mMean, stats.mP95);
    }

    void runMobs(const Options &options) {
        ServerNetworkHandler owner("Actor tick bench", "", 1);
        Level &level = prepareFloor(owner);
        // a step of a little over two blocks: the grid stays inside the floor up to about 3000 mobs
        const std::vector<Vector3f> points = grid(options.mMobs, 2.2f);
        const size_t typeCount = sizeof(MOB_TYPES) / sizeof(MOB_TYPES[0]);
        int32_t spawned = 0;
        for (int32_t index = 0; index < options.mMobs; index++) {
            if (owner.spawnActor(level, MOB_TYPES[(size_t) index % typeCount], points[(size_t) index]) != nullptr)
                spawned++;
        }

        std::vector<double> actors;
        actors.reserve((size_t) options.mTicks);
        for (int32_t tick = 0; tick < options.mWarmup + options.mTicks; tick++) {
            ServerTickProbe::advance(owner);
            const Clock::time_point start = Clock::now();
            owner.tickActors();
            if (tick >= options.mWarmup)
                actors.push_back(millisecondsSince(start));
        }

        std::printf("mobs: %d spawned, %zu actors after %d ticks\n", spawned, owner.getActors().size(),
                    options.mWarmup + options.mTicks);
        report("mobs", "actors", actors);
    }

    // walks a square, one side every SQUARE_SIDE_TICKS, the players out of step with each other
    Vector3f squareDirection(int64_t tick, int32_t phase) {
        static const Vector3f SIDES[] = {Vector3f(1.0f, 0.0f, 0.0f), Vector3f(0.0f, 0.0f, 1.0f),
                                         Vector3f(-1.0f, 0.0f, 0.0f), Vector3f(0.0f, 0.0f, -1.0f)};
        return SIDES[((tick + phase) / SQUARE_SIDE_TICKS) % 4];
    }

    void runPlayers(const Options &options) {
        ServerNetworkHandler owner("Actor tick bench", "", options.mPlayers + 1);
        Level &level = prepareFloor(owner);
        // a spawn refuses once the player map would rehash
        owner.getPlayers().reserve((size_t) options.mPlayers + 1);
        const std::vector<Vector3f> points = grid(options.mPlayers, 4.0f);
        std::vector<ServerPlayer *> players;
        for (int32_t index = 0; index < options.mPlayers; index++) {
            ServerPlayer *player = owner.spawnSimulatedPlayer("bench" + std::to_string(index), level,
                                                              points[(size_t) index], 0.0f, 0);
            if (player == nullptr)
                continue;
            player->getSimulatedController()->setSprinting(index % 3 == 0);
            players.push_back(player);
        }

        std::vector<double> playerTimes;
        std::vector<double> actorTimes;
        std::vector<double> totals;
        playerTimes.reserve((size_t) options.mTicks);
        actorTimes.reserve((size_t) options.mTicks);
        totals.reserve((size_t) options.mTicks);
        for (int32_t tick = 0; tick < options.mWarmup + options.mTicks; tick++) {
            ServerTickProbe::advance(owner);
            const int64_t now = owner.getCurrentTick();
            for (size_t index = 0; index < players.size(); index++) {
                SimulatedPlayerController *controller = players[index]->getSimulatedController();
                controller->moveInDirection(squareDirection(now, (int32_t) index * 7), true);
                if (index % 5 == 0 && now % 30 == 0)
                    controller->jump(owner, *players[index]);
            }

            const Clock::time_point start = Clock::now();
            ServerTickProbe::tickPlayers(owner);
            const Clock::time_point actorsStart = Clock::now();
            owner.tickActors();
            const Clock::time_point catchUpStart = Clock::now();
            ServerTickProbe::catchUp(owner);
            const Clock::time_point end = Clock::now();
            if (tick < options.mWarmup)
                continue;
            const auto milliseconds = [](Clock::time_point from, Clock::time_point to) {
                return std::chrono::duration<double, std::milli>(to - from).count();
            };
            playerTimes.push_back(milliseconds(start, actorsStart) + milliseconds(catchUpStart, end));
            actorTimes.push_back(milliseconds(actorsStart, catchUpStart));
            totals.push_back(milliseconds(start, end));
        }

        std::printf("players: %zu spawned, %zu online after %d ticks\n", players.size(), owner.getPlayers().size(),
                    options.mWarmup + options.mTicks);
        report("players", "players", playerTimes);
        report("players", "actors", actorTimes);
        report("players", "total", totals);
    }

    bool parse(int argc, char **argv, Options &options) {
        for (int index = 1; index < argc; index++) {
            const char *argument = argv[index];
            const bool hasValue = index + 1 < argc;
            if (std::strcmp(argument, "mobs") == 0 || std::strcmp(argument, "players") == 0
                || std::strcmp(argument, "all") == 0)
                options.mScenario = argument;
            else if (std::strcmp(argument, "--ticks") == 0 && hasValue)
                options.mTicks = std::atoi(argv[++index]);
            else if (std::strcmp(argument, "--warmup") == 0 && hasValue)
                options.mWarmup = std::atoi(argv[++index]);
            else if (std::strcmp(argument, "--mobs") == 0 && hasValue)
                options.mMobs = std::atoi(argv[++index]);
            else if (std::strcmp(argument, "--players") == 0 && hasValue)
                options.mPlayers = std::atoi(argv[++index]);
            else
                return false;
        }
        return options.mTicks > 0 && options.mWarmup >= 0 && options.mMobs > 0 && options.mPlayers > 0;
    }
}

int main(int argc, char **argv) {
    Options options;
    if (!parse(argc, argv, options)) {
        std::fprintf(stderr,
                     "usage: FalconActorTickBench [mobs|players|all] [--ticks n] [--warmup n] [--mobs n] "
                     "[--players n]\n");
        return 2;
    }

    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-actor-bench-" + std::to_string(Clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        if (options.mScenario != "players")
            runMobs(options);
        if (options.mScenario != "mobs")
            runPlayers(options);
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
