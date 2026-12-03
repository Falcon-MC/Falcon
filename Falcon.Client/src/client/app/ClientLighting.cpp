#include "client/Client.h"
#include "client/WorldClock.h"

#include <algorithm>
#include <cmath>

namespace kestrel {

void Client::drawPrecipitation(mod::WorldPainter& painter, double now)
{
    const float strength = lightingWeather.shownRain();
    const auto& snapshot = seenSessionSnapshot;
    if (!snapshot || !snapshot->loaded || strength <= 0.01f || timeState.dimension != 0) {
        nextPrecipitationScan = 0.0;
        return;
    }
    const auto& blocks = *snapshot->loaded;
    const auto area = snapshot->cameraBlocks ? snapshot->cameraBlocks : snapshot->nearby;
    if (!area || area->dimension != blocks.dimension || !blocks.assets) return;

    constexpr int radius = 12;
    const std::array<int32_t, 3> center { int32_t(std::floor(camera.x())), int32_t(std::floor(camera.y())), int32_t(std::floor(camera.z())) };
    const int bottom = center[1] - radius;
    const int top = center[1] + radius;
    if (now >= nextPrecipitationScan || center != precipitationCenter || precipitationDimension != blocks.dimension) {
        precipitationCenter = center;
        precipitationDimension = blocks.dimension;
        nextPrecipitationScan = now + 0.25;
        precipitationColumns.clear();
        for (int dz = -radius; dz <= radius; ++dz) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (dx * dx + dz * dz > radius * radius) continue;
                const int32_t x = center[0] + dx, z = center[2] + dz;
                const int32_t sx = (x >> 4) - area->base[0], sy = (center[1] >> 4) - area->base[1], sz = (z >> 4) - area->base[2];
                if (sx < 0 || sy < 0 || sz < 0 || sx >= NearbyBlocks::Span || sy >= NearbyBlocks::Span || sz >= NearbyBlocks::Span) continue;
                const size_t slot = size_t((sx * NearbyBlocks::Span + sy) * NearbyBlocks::Span + sz);
                if (slot >= area->biomes.size() || !area->biomes[slot]) continue;
                const auto biome = area->biomes[slot]->runtimeId(x & 15, center[1] & 15, z & 15);
                const auto& climate = blocks.assets->biomeTints().colors(biome);
                if (!climate.precipitation) continue;
                int32_t ground = bottom;
                for (int32_t section = std::max(19, top >> 4); section >= (bottom >> 4) && ground == bottom; --section) {
                    const auto sub = blocks.subChunks.find({ blocks.dimension, x >> 4, section, z >> 4 });
                    if (sub == blocks.subChunks.end()) continue;
                    for (int localY = 15; localY >= 0; --localY) {
                        const int32_t y = section * 16 + localY;
                        const uint32_t value = sub->second->runtimeId(0, x & 15, localY, z & 15);
                        if (value == world::ImplicitAir) continue;
                        const auto& visual = blocks.assets->visual(value, blocks.ids.hashed, blocks.ids.sequential.get());
                        if (!(visual.flags & (world::FlagOccludesFullFace | world::FlagLeafModel)) && !visual.liquid) continue;
                        ground = y + 1;
                        break;
                    }
                }
                if (ground < top) precipitationColumns.push_back({ x, z, ground, climate.snowyAt(std::max(center[1], ground)) });
            }
        }
    }

    std::vector<std::pair<mod::Vec3, mod::Vec3>> rain, snow;
    for (const auto& column : precipitationColumns) {
        uint32_t seed = uint32_t(column.x) * 0x85ebca6bu ^ uint32_t(column.z) * 0xc2b2ae35u;
        auto random = [&] {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<double>(seed >> 8) / 16777216.0;
        };
        for (int drop = 0; drop < 3; ++drop) {
            double x = column.x + random(), z = column.z + random();
            const double speed = column.snow ? 0.9 + random() * 0.7 : 12.0 + random() * 5.0;
            const double phase = random() * (2 * radius);
            const double y = top - std::fmod(now * speed + phase, 2 * radius);
            const double size = column.snow ? 0.035 + random() * 0.04 : 0.35 + random() * 0.25;
            if (y - size < column.bottom) continue;
            if (column.snow) {
                x += 0.18 * std::sin(now * 2.0 + phase);
                z += 0.13 * std::cos(now * 1.4 + phase);
                snow.emplace_back(mod::Vec3 { x, y, z }, mod::Vec3 { x, y - size, z });
            } else {
                rain.emplace_back(mod::Vec3 { x, y, z }, mod::Vec3 { x, y - size, z });
            }
        }
    }
    if (!rain.empty()) painter.lines(rain, { 149, 179, 214, uint8_t(124 * strength) }, 0.018f, false);
    if (!snow.empty()) painter.lines(snow, { 245, 249, 255, uint8_t(210 * strength) }, 0.045f, false);
}

/** Keeps environment light, actor sampling and canvas text on the same lightmap inputs. */
void Client::updateWorldLighting(float deltaSeconds)
{
    unsigned precipitationSamples = 0;
    const auto area = seenSessionSnapshot ? (seenSessionSnapshot->cameraBlocks ? seenSessionSnapshot->cameraBlocks : seenSessionSnapshot->nearby) : nullptr;
    if (area && blockAssets && area->dimension == timeState.dimension) {
        static constexpr int Offsets[9][2] = { {0,0}, {-12,0}, {-8,-8}, {0,-12}, {8,-8}, {12,0}, {8,8}, {0,12}, {-8,8} };
        for (int height : { 0, -3, 3 }) {
            for (const auto& offset : Offsets) {
                const int32_t x = int32_t(std::floor(camera.x())) + offset[0];
                const int32_t y = int32_t(std::floor(camera.y())) + height;
                const int32_t z = int32_t(std::floor(camera.z())) + offset[1];
                const int32_t sx = (x >> 4) - area->base[0], sy = (y >> 4) - area->base[1], sz = (z >> 4) - area->base[2];
                if (sx < 0 || sy < 0 || sz < 0 || sx >= NearbyBlocks::Span || sy >= NearbyBlocks::Span || sz >= NearbyBlocks::Span) continue;
                const size_t slot = size_t((sx * NearbyBlocks::Span + sy) * NearbyBlocks::Span + sz);
                if (slot >= area->biomes.size() || !area->biomes[slot]) continue;
                const uint32_t biome = area->biomes[slot]->runtimeId(x & 15, y & 15, z & 15);
                precipitationSamples += blockAssets->biomeTints().colors(biome).precipitation;
            }
        }
    }
    lightingWeather.advance(timeState.rainLevel, timeState.thunderLevel, timeState.dimension, deltaSeconds, precipitationSamples);
    worldLighting = lightmapAt(currentWorldTime(timeState), lightingWeather.fogLevel(), lightingWeather.shownThunder());
    worldLighting.sunrise = lightmapAt(currentWorldTime(timeState), lightingWeather.shownRain(), 0.0f).sunrise;
    std::unordered_set<uint64_t> bolts;
    for (const ActorView& actor : actorViews) {
        if (actor.identifier != "minecraft:lightning_bolt") continue;
        bolts.insert(actor.runtimeId);
        if (!lightningActors.contains(actor.runtimeId)) lightningAt = secondsNow();
    }
    lightningActors = std::move(bolts);
    worldLighting.lightning = timeState.dimension == 0 && lightningAt >= 0.0 && secondsNow() - lightningAt < 0.25;
    worldLighting.brightness = float(std::clamp(menu.brightness(), menu::MinBrightness, menu::MaxBrightness)) / float(menu::MaxBrightness);
    bool darknessActive = false;
    const double effectNow = secondsNow();
    for (const HudEffect& effect : hudState.effects) {
        if (effect.id == 30 && (effect.expires < 0.0 || effect.expires > effectNow)) darknessActive = true;
    }
    const float fade = std::max(deltaSeconds, 0.0f);
    auto approach = [fade](float value, float target) { return value + std::clamp(target - value, -fade, fade); };
    darknessStrength = approach(darknessStrength, darknessActive ? 1.0f : 0.0f);
    visionStrength = approach(visionStrength, nightVisionStrength() > 0.0f ? 1.0f : 0.0f);
    worldLighting.nightVision = serverCamera.playerEffects() ? visionStrength : 0.0f;
    worldLighting.nightVision = std::max(worldLighting.nightVision, visuals.brightness.value_or(0.0f));
    worldLighting.darkness = serverCamera.playerEffects() ? darknessStrength * float(std::clamp(menu.option("darkness", 100), 0, 100)) / 100.0f : 0.0f;
    worldLighting.darknessPulse = std::max(0.0f, std::cos(float(currentWorldTime(timeState)) * 0.07853982f) * 0.45f * worldLighting.darkness);
}

}
