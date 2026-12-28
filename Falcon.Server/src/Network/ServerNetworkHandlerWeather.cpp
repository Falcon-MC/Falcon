#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"
#include "World/Level/Block/LightningRodBlock.h"

#include "World/Actor/Misc/LightningBoltActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Level.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Scripting/ScriptEngine.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <random>
#include <string>

namespace {
    const int32_t WEATHER_MIN_DURATION = 12000;
    const int32_t WEATHER_CLEAR_SPAN = 168000;
    const int32_t RAIN_SPAN = 12000;
    const int32_t THUNDER_MIN_DURATION = 3600;
    const int32_t THUNDER_SPAN = 12000;
    const int32_t LIGHTNING_CHANCE = 100000;

    std::mt19937 &weatherRandom() {
        static std::mt19937 generator{std::random_device{}()};
        return generator;
    }

    int32_t randomBetween(int32_t minimum, int32_t span) {
        std::uniform_int_distribution<int32_t> distribution(0, span - 1);
        return distribution(weatherRandom()) + minimum;
    }

    bool allowsWeatherChange(EventSignal<WeatherChangeBeforeEvent> &signal, Level &level, bool state) {
        if (!signal.hasSubscribers())
            return true;

        WeatherChangeBeforeEvent event(level, state);
        signal.emit(event);
        return !event.isCancelled();
    }

    const char *weatherName(bool raining, bool thundering) {
        if (!raining)
            return "Clear";
        return thundering ? "Thunder" : "Rain";
    }

    // false when a script cancelled; otherwise raining, thundering and duration hold what scripts chose
    bool scriptsAllowWeather(ScriptEngine &scripts, const Level &level, bool &raining, bool &thundering,
                             int32_t &duration) {
        const std::string previous = weatherName(level.isRaining(), level.isThundering());
        std::string next = weatherName(raining, thundering);
        if (next == previous)
            return true;

        if (scripts.beforeWeatherChange(previous, next, duration))
            return false;
        raining = next != "Clear";
        thundering = next == "Thunder";
        return true;
    }

    void notifyWeather(ScriptEngine &scripts, const Level &level, const std::string &previous) {
        const std::string current = weatherName(level.isRaining(), level.isThundering());
        if (current != previous)
            scripts.onWeatherChange("minecraft:overworld", previous, current);
    }
}

void ServerNetworkHandler::sendWeatherTo(ServerPlayer &player) {
    Level &level = getWorldFor(player).getOverworld();

    LevelEventPacket rain;
    rain.mEventId = level.isRaining() ? LevelEventPacket::StartRain : LevelEventPacket::StopRain;
    rain.mPosition = Vector3f(0.0f, 0.0f, 0.0f);
    rain.mData = level.isRaining() ? level.getRainTime() : 0;
    mNetworkHandler->send(player.getNetworkIdentifier(), rain, mCodecContext);

    LevelEventPacket thunder;
    thunder.mEventId = level.isThundering() ? LevelEventPacket::StartThunder : LevelEventPacket::StopThunder;
    thunder.mPosition = Vector3f(0.0f, 0.0f, 0.0f);
    thunder.mData = level.isThundering() ? level.getThunderTime() : 0;
    mNetworkHandler->send(player.getNetworkIdentifier(), thunder, mCodecContext);
}

void ServerNetworkHandler::broadcastWeather(World &world) {
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && entry.second.getWorldId() == world.getId())
            sendWeatherTo(entry.second);
    }
}

bool ServerNetworkHandler::_applyWeather(World &world, bool raining, bool thundering, int32_t duration,
                                         WeatherTimer timer) {
    Level &level = world.getOverworld();
    const std::string previous = weatherName(level.isRaining(), level.isThundering());
    if (!scriptsAllowWeather(mScriptEngine, level, raining, thundering, duration))
        return false;

    // a script can turn rain into thunder, and clearing rain also ends a storm
    const bool rainChanged = raining != level.isRaining();
    const bool thunderChanged = thundering != level.isThundering();
    if (rainChanged && !allowsWeatherChange(mEventBus.before().mRainChange, level, raining))
        return false;
    if (thunderChanged && !allowsWeatherChange(mEventBus.before().mThunderChange, level, thundering))
        return false;

    level.setRainingState(raining);
    level.setThunderingState(thundering);
    if (rainChanged || timer != WeatherTimer::Thunder)
        level.setRainTime(duration);
    if (thunderChanged || timer != WeatherTimer::Rain)
        level.setThunderTime(duration);
    notifyWeather(mScriptEngine, level, previous);
    broadcastWeather(world);
    return true;
}

bool ServerNetworkHandler::setWeather(World &world, bool raining, bool thundering, int32_t duration) {
    if (duration < 1 || (thundering && !raining))
        return false;
    return _applyWeather(world, raining, thundering, duration, WeatherTimer::Both);
}

void ServerNetworkHandler::setRaining(World &world, bool raining) {
    const bool thunder = raining && world.getOverworld().isThundering();
    const int32_t duration = randomBetween(WEATHER_MIN_DURATION, raining ? RAIN_SPAN : WEATHER_CLEAR_SPAN);
    _applyWeather(world, raining, thunder, duration, WeatherTimer::Rain);
}

void ServerNetworkHandler::setThundering(World &world, bool thundering) {
    const bool rain = thundering || world.getOverworld().isRaining();
    const int32_t duration = thundering ? randomBetween(THUNDER_MIN_DURATION, THUNDER_SPAN)
                                        : randomBetween(WEATHER_MIN_DURATION, WEATHER_CLEAR_SPAN);
    _applyWeather(world, rain, thundering, duration, WeatherTimer::Thunder);
}

void ServerNetworkHandler::strikeLightning(Level &level, const Vector3f &position) {
    spawnActor(level, LightningBoltActor::IDENTIFIER, position);
}

void ServerNetworkHandler::tickWeather() {
    for (World *world: mWorlds.getWorlds())
        _tickWeather(*world);
}

void ServerNetworkHandler::_tickWeather(World &world) {
    Level &level = world.getOverworld();
    // the levels move before the states change: the game ticks Weather ahead of its server update
    level.tickWeatherLevels();
    if (level.getGameRules().getBool("doweathercycle")) {
        level.setRainTime(level.getRainTime() - 1);
        if (level.getRainTime() <= 0) {
            setRaining(world, !level.isRaining());
            // reschedule an expired timer even if the change was vetoed
            if (level.getRainTime() <= 0)
                level.setRainTime(randomBetween(WEATHER_MIN_DURATION, level.isRaining() ? RAIN_SPAN : WEATHER_CLEAR_SPAN));
        }

        level.setThunderTime(level.getThunderTime() - 1);
        if (level.getThunderTime() <= 0) {
            setThundering(world, !level.isThundering());
            if (level.getThunderTime() <= 0)
                level.setThunderTime(level.isThundering() ? randomBetween(THUNDER_MIN_DURATION, THUNDER_SPAN)
                                                          : randomBetween(WEATHER_MIN_DURATION, WEATHER_CLEAR_SPAN));
        }
    }

    if (!level.isThundering())
        return;

    std::uniform_int_distribution<int32_t> strike(0, LIGHTNING_CHANCE - 1);
    std::uniform_int_distribution<int32_t> offset(0, 15);

    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (!player.isSpawned() || !player.isIn(level))
            continue;

        if (strike(weatherRandom()) != 0)
            continue;

        const Vector3f playerPosition = player.getPosition();
        const int32_t chunkX = ((int32_t) std::floor(playerPosition.x) >> 4) << 4;
        const int32_t chunkZ = ((int32_t) std::floor(playerPosition.z) >> 4) << 4;
        const int32_t targetX = chunkX + offset(weatherRandom());
        const int32_t targetZ = chunkZ + offset(weatherRandom());

        // from the build limit at most: a player far above it would have every empty block below scanned
        int32_t surfaceY = (int32_t) std::min(std::floor(playerPosition.y) + 16.0f, (float) level.getMaxY());
        while (surfaceY > 0 && !level.isSolidAt(targetX, surfaceY, targetZ))
            --surfaceY;

        // a lightning rod near the top block takes the bolt at its own position
        const std::optional<Vector3i> rod = LightningRodBlock::findAttractingRod(
                level, Vector3i(targetX, surfaceY + 1, targetZ));
        if (rod.has_value()) {
            strikeLightning(level, Vector3f((float) rod->x, (float) rod->y, (float) rod->z));
            continue;
        }

        if (!level.canRainAt(targetX, targetZ))
            continue;

        strikeLightning(level, Vector3f((float) targetX + 0.5f, (float) (surfaceY + 1), (float) targetZ + 0.5f));
    }
}
