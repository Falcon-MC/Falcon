#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorClassRegistry.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileHitSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // a mob standing in a lingering cloud gets its effect, like a player does
    void run() {
        ServerNetworkHandler owner("Lingering cloud", "", 1);
        EntityDefinitions::initialize();
        Level &level = owner.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        const BlockState stone = VanillaBlocks::fromIdentifier("minecraft:stone")->toBlockState();
        for (int32_t x = 0; x < 16; ++x) {
            for (int32_t z = 0; z < 16; ++z)
                level.setBlock(Vector3i(x, 99, z), stone, false);
        }

        ServerActor *cow = owner.spawnActor(level, "minecraft:cow", Vector3f(8.5f, 100.0f, 8.5f));
        require(cow != nullptr, "no fixture cow");
        ServerNetworkHandler::AreaEffectCloudSettings settings;
        // potion 17: slowness
        settings.mPotionId = 17;
        settings.mRadius = 3.0f;
        ServerActor *cloud = owner.spawnAreaEffectCloud(level, Vector3f(8.5f, 100.0f, 8.5f), settings);
        require(cloud != nullptr, "no fixture cloud");

        owner.tickActors();
        require(cow->hasEffect(MobEffectId::Slowness), "the cow in the cloud got no effect");
        require(!cloud->hasEffect(MobEffectId::Slowness), "the cloud applied its potion to itself");

        const FalconServerApi &api = PluginServerApi::get();
        LoadedPlugin listener;
        listener.mDescription.mName = "Cloud fixture";
        listener.mEnabled = true;
        const auto change = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_AREA_EFFECT_CLOUD_APPLY, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *) {
                    PluginServerApi::get().eventSetData(event, "{\"effects\":[[1,200,1,false,true]]}");
                }, nullptr);
        ServerActor *second = owner.spawnActor(level, "minecraft:cow", Vector3f(3.5f, 100.0f, 3.5f));
        require(second != nullptr, "no second fixture cow");
        settings.mReapplicationDelay = 1;
        require(owner.spawnAreaEffectCloud(level, second->getPosition(), settings) != nullptr, "no second fixture cloud");
        owner.tickActors();
        api.unsubscribe(change);
        const auto *speed = second->getEffect(MobEffectId::Speed);
        require(speed != nullptr && speed->mAmplifier == 1 && speed->mDuration == 200
                        && !speed->mParticles && speed->mAmbient,
                "plugin replacement effect was ignored or lost its attributes");
        require(!second->hasEffect(MobEffectId::Slowness), "replaced effect still reached the target");

        auto *later = owner.spawnActor(level, "minecraft:cow", second->getPosition());
        require(later != nullptr, "no fixture cow for a later application");
        for (int tick = 0; tick < 15 && !later->hasEffect(MobEffectId::Speed); ++tick)
            owner.tickActors();
        require(later->hasEffect(MobEffectId::Speed) && !later->hasEffect(MobEffectId::Slowness),
                "plugin replacement did not persist to the next application");

        auto *untouched = owner.spawnActor(level, "minecraft:cow", Vector3f(12.5f, 100.0f, 3.5f));
        require(untouched != nullptr, "no fixture cow for a cancelled application");
        auto *cancelledCloud = owner.spawnAreaEffectCloud(level, untouched->getPosition(), settings);
        require(cancelledCloud != nullptr, "no fixture cloud for a cancelled application");
        FalconEntity *cancelledHandle = reinterpret_cast<FalconEntity *>(cancelledCloud);
        const auto veto = api.subscribe(
                PluginManager::toHandle(listener), FALCON_EVENT_AREA_EFFECT_CLOUD_APPLY, FALCON_PRIORITY_NORMAL, 0,
                [](FalconEvent *event, void *data) {
                    const auto &api = PluginServerApi::get();
                    if (api.eventEntity(event) != *static_cast<FalconEntity **>(data))
                        return;
                    api.eventSetData(event, "{\"effects\":[[1,200,1,false,true]]}");
                    api.eventSetCancelled(event, 1);
                }, &cancelledHandle);
        require(veto != 0, "could not subscribe to the cloud application event");
        owner.tickActors();
        api.unsubscribe(veto);
        require(!untouched->hasEffect(MobEffectId::Speed) && !untouched->hasEffect(MobEffectId::Slowness),
                "a cancelled cloud application reached its target");
        for (int tick = 0; tick < 15 && !untouched->hasEffect(MobEffectId::Slowness); ++tick)
            owner.tickActors();
        require(untouched->hasEffect(MobEffectId::Slowness) && !untouched->hasEffect(MobEffectId::Speed),
                "a cancelled cloud application changed the next batch of effects");

        struct ExpectedCloud {
            int32_t mAux;
            MobEffectId mEffect;
            int32_t mTicks;
            int32_t mAmplifier;
        };
        const ExpectedCloud cases[] = {
                {42, MobEffectId::Slowness, 100, 3},
                {43, MobEffectId::WindCharged, 900, 0},
                {45, MobEffectId::Oozing, 900, 0},
                {46, MobEffectId::Infested, 900, 0},
        };
        const Vector3f high(8.5f, 110.0f, 8.5f);
        ServerActor *recipient = owner.spawnActor(level, "minecraft:cow", high);
        require(recipient != nullptr, "no cow for the brewed lingering potions");
        for (const ExpectedCloud &expected: cases) {
            auto *bottle = dynamic_cast<PotionActor *>(owner.spawnActor(level, "minecraft:lingering_potion", high));
            require(bottle != nullptr, "could not spawn the lingering potion");
            bottle->setPotionId(expected.mAux);
            ProjectileHit hit;
            hit.mPosition = high;
            hit.mTarget = recipient;
            require(ProjectileHitSystem::strike(owner, *bottle, hit), "the lingering potion did not break");
            owner.removeActor(bottle->getUniqueId());
            require(!recipient->hasEffect(expected.mEffect), "a lingering potion applied its effect at impact");
            for (int tick = 0; tick < 30 && !recipient->hasEffect(expected.mEffect); ++tick) {
                recipient->setPosition(high);
                recipient->setMotion(Vector3f());
                owner.tickActors();
            }
            const MobEffectInstance *effect = recipient->getEffect(expected.mEffect);
            require(effect && effect->mDuration == expected.mTicks && effect->mAmplifier == expected.mAmplifier,
                    "incorrect effect from the cloud of potion " + std::to_string(expected.mAux));
        }

        const std::unique_ptr<ServerActor> reloaded = ActorClassRegistry::create(1, "minecraft:area_effect_cloud");
        require(reloaded != nullptr && !reloaded->shouldSave(), "a cloud is saved without the state that drives it");
        require(ActorClassRegistry::getSize("minecraft:area_effect_cloud").mWidth == 3.0f, "the cloud lost its size");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-lingering-cloud-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run();
    } catch (const std::exception &error) {
        std::clog << "Lingering cloud regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
