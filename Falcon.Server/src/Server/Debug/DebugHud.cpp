#include "Server/Debug/DebugHud.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Chunk/ChunkWorker.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#else
#include <unistd.h>
#endif

namespace {
    const uint32_t REFRESH_TICKS = 20;
    const double TICKS_PER_SECOND = 20.0;
    const double BYTES_PER_MEGABYTE = 1024.0 * 1024.0;
    const float WARNING_LOAD = 0.5f;
    const float CRITICAL_LOAD = 0.8f;

    uint64_t residentBytes() {
#if defined(_WIN32)
        PROCESS_MEMORY_COUNTERS counters;
        // kernel32 entry point: no psapi import library needed
        if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
            return (uint64_t) counters.WorkingSetSize;
        return 0;
#elif defined(__APPLE__)
        mach_task_basic_info info;
        mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
        if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t) &info, &count) == KERN_SUCCESS)
            return (uint64_t) info.resident_size;
        return 0;
#else
        std::ifstream statm("/proc/self/statm");
        uint64_t totalPages = 0;
        uint64_t residentPages = 0;
        statm >> totalPages >> residentPages;
        return residentPages * (uint64_t) sysconf(_SC_PAGESIZE);
#endif
    }

    PlayerBossBars::Color colorForLoad(float load) {
        if (load >= CRITICAL_LOAD)
            return PlayerBossBars::Color::Red;
        return load >= WARNING_LOAD ? PlayerBossBars::Color::Yellow : PlayerBossBars::Color::Green;
    }

    // the run of the player's dimension, or any other: it goes on when they leave
    const Level *findPregen(ServerNetworkHandler &owner, ServerPlayer &player) {
        const Level &own = owner.getLevelFor(player);
        if (own.isPregenActive())
            return &own;
        for (World *world: owner.getWorlds().getWorlds()) {
            for (const Level *level: world->getLevels()) {
                if (level->isPregenActive())
                    return level;
            }
        }
        return nullptr;
    }

    // "2d 3h", "3h 12m", "4m 10s"
    std::string timeLeft(double seconds) {
        const uint64_t total = (uint64_t) seconds;
        const auto pair = [](uint64_t large, const char *largeUnit, uint64_t small, const char *smallUnit) {
            return std::to_string(large) + largeUnit + " " + std::to_string(small) + smallUnit;
        };
        if (total >= 86400)
            return pair(total / 86400, "d", total % 86400 / 3600, "h");
        if (total >= 3600)
            return pair(total / 3600, "h", total % 3600 / 60, "m");
        return total >= 60 ? pair(total / 60, "m", total % 60, "s") : std::to_string(total) + "s";
    }

    std::string format(const char *pattern, double first, double second, double third) {
        char buffer[96];
        std::snprintf(buffer, sizeof(buffer), pattern, first, second, third);
        return buffer;
    }
}

void DebugHud::setPage(ServerPlayer &player, Page page) {
    mPage = page;
    mTicksUntilRefresh = 0;
    if (page == Page::Off && mBar != 0) {
        player.getBossBars().remove(mBar);
        mBar = 0;
    }
}

void DebugHud::tick(ServerNetworkHandler &owner, ServerPlayer &player) {
    if (mPage == Page::Off)
        return;

    // a deopped player stops reading the server state
    if (!player.isOp()) {
        setPage(player, Page::Off);
        return;
    }

    if (mTicksUntilRefresh > 0) {
        --mTicksUntilRefresh;
        return;
    }
    mTicksUntilRefresh = REFRESH_TICKS;

    const double millisecondsPerTick = owner.getMillisecondsPerTick();
    const double tickBudget = 1000.0 / TICKS_PER_SECOND;
    std::string title;
    float load = 0.0f;
    switch (mPage) {
        case Page::Performance: {
            const double ticksPerSecond = millisecondsPerTick <= 0.0
                                                  ? TICKS_PER_SECOND
                                                  : std::min(TICKS_PER_SECOND, 1000.0 / millisecondsPerTick);
            title = format("TPS %.2f  MSPT %.2f  peak %.2f", ticksPerSecond, millisecondsPerTick,
                           owner.getPeakMillisecondsPerTick());
            load = (float) (millisecondsPerTick / tickBudget);
            break;
        }
        case Page::Generation: {
            const Level &level = owner.getLevelFor(player);
            const ChunkWorker *worker = level.getChunkWorker();
            const size_t pending = worker == nullptr ? 0 : worker->getPendingTaskCount();
            const uint64_t generated = worker == nullptr ? 0 : worker->getGeneratedCount();
            title = format("Chunks %.0f  pending %.0f  generated %.0f", (double) level.getLoadedChunkCount(),
                           (double) pending, (double) generated);
            const size_t threads = worker == nullptr ? 1 : std::max<size_t>(1, worker->getThreadCount());
            load = std::min(1.0f, (float) pending / (float) (threads * 64));
            break;
        }
        case Page::Network: {
            size_t online = 0;
            for (const auto &entry: owner.getPlayers()) {
                if (entry.second.isSpawned())
                    ++online;
            }
            title = format("Players %.0f/%.0f  chunks sent to you %.0f", (double) online,
                           (double) owner.getMaxPlayers(), (double) player.getSentChunkCount());
            load = (float) online / (float) std::max(1, (int) owner.getMaxPlayers());
            break;
        }
        case Page::Memory: {
            const double megabytes = (double) residentBytes() / BYTES_PER_MEGABYTE;
            title = format("Memory %.0f MB  chunks %.0f", megabytes,
                           (double) owner.getLevelFor(player).getLoadedChunkCount(), 0.0);
            load = 0.0f;
            break;
        }
        case Page::Pregen: {
            const Level *level = findPregen(owner, player);
            if (level == nullptr) {
                setPage(player, Page::Off);
                return;
            }
            const uint32_t done = level->getPregenDone();
            const uint32_t total = level->getPregenTotal();
            const double rate = level->getPregenRate();
            title = "Pregen " + std::to_string(done) + "/" + std::to_string(total);
            if (rate > 0.0)
                title += format("  %.1f chunks/s  ", rate, 0.0, 0.0) + timeLeft((double) (total - done) / rate) + " left";
            load = (float) ((double) done / (double) std::max<uint32_t>(1, total));
            break;
        }
        case Page::Off:
            return;
    }

    load = std::min(1.0f, std::max(0.0f, load));
    // progress is no load: it never turns red
    const PlayerBossBars::Color color = mPage == Page::Pregen ? PlayerBossBars::Color::Blue : colorForLoad(load);
    PlayerBossBars &bars = player.getBossBars();
    if (mBar == 0)
        mBar = bars.add(title, load, color);
    else
        bars.update(mBar, title, load, color);
}
