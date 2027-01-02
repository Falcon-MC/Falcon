#include "Network/ServerNetworkHandler.h"
#include "Server/PropertiesSettings.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/EvocationFangActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/MobEffect.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileHitSystem.h"
#include "World/Actor/Projectile/ProjectileOnHit.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/LevelGen/Biome/BiomeIds.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Projectile impacts", "", 1};
        Level *mLevel = nullptr;

        explicit Arena(const std::filesystem::path &directory) {
            const std::filesystem::path path = directory / "normal.properties";
            std::ofstream(path) << "difficulty=normal\n";
            mOwner.setProperties(PropertiesSettings(path.string()));
            mLevel = &mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
            mLevel->setSpawnPosition(Vector3i(500, 64, 500));
            // wide: a homing bullet's random legs can carry it 100 blocks off, and a chunk it reads out of memory
            // would be generated with terrain
            for (int32_t x = -8; x <= 8; x++) {
                for (int32_t z = -8; z <= 8; z++) {
                    // the opened world has generated the chunk its random seed spawns in, and an existing chunk
                    // wins the insert
                    mLevel->dropChunk(x, z);
                    mLevel->insertChunk(LevelChunk(x, z)).setPopulated(true);
                }
            }
        }

        ServerActor &spawn(const char *identifier, const Vector3f &position) {
            ServerActor *actor = mOwner.spawnActor(*mLevel, identifier, position);
            require(actor != nullptr, std::string("could not spawn ") + identifier);
            return *actor;
        }

        bool alive(int64_t id) {
            return mOwner.getActors().count(id) == 1;
        }
    };

    // held still for two ticks, then sent along +z
    ServerActor &launch(Arena &arena, const char *identifier, const Vector3f &from) {
        ServerActor &projectile = arena.spawn(identifier, from);
        projectile.setProjectile(true);
        for (int32_t tick = 0; tick < 2; ++tick) {
            projectile.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            projectile.setPosition(from);
            arena.mOwner.tickActors();
        }
        projectile.setMotion(Vector3f(0.0f, 0.0f, 0.5f));
        return projectile;
    }

    // flies into a cow standing in its way; true once the cow was struck
    float hitCow(Arena &arena, const char *identifier, float x, ServerActor *&cowOut, float height = 100.4f) {
        ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(x, 100.0f, 6.5f));
        cowOut = &cow;
        const float before = cow.getHealth();
        ServerActor &projectile = launch(arena, identifier, Vector3f(x, height, 3.5f));
        const int64_t id = projectile.getUniqueId();
        // held where it stands: a falling or wandering cow can leave the projectile's path
        const Vector3f standing = cow.getPosition();
        for (int32_t tick = 0; tick < 20 && arena.alive(id); ++tick) {
            cow.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            cow.setPosition(standing);
            arena.mOwner.tickActors();
        }
        return before - cow.getHealth();
    }

    void smallFireball(Arena &arena) {
        ServerActor *cow = nullptr;
        const float dealt = hitCow(arena, "minecraft:small_fireball", -20.5f, cow);
        require(dealt == 5.0f, "a small fireball did not deal 5, dealt " + std::to_string(dealt));
        require(cow->isOnFire(), "a small fireball did not set the cow alight");

        // into a wall: the cell it came through burns
        Level &level = *arena.mLevel;
        for (int32_t y = 99; y <= 102; ++y)
            level.setBlockState(-24, y, 8, BlockState("minecraft:stone"));
        level.setBlockState(-24, 99, 7, BlockState("minecraft:stone"));
        ServerActor &fireball = launch(arena, "minecraft:small_fireball", Vector3f(-23.5f, 100.4f, 4.5f));
        const int64_t id = fireball.getUniqueId();
        for (int32_t tick = 0; tick < 20 && arena.alive(id); ++tick)
            arena.mOwner.tickActors();
        require(level.getBlockState(-24, 100, 7).mName == "minecraft:fire",
                "a small fireball did not set fire before the wall, found "
                        + level.getBlockState(-24, 100, 7).mName);
    }

    void ghastFireball(Arena &arena) {
        Level &level = *arena.mLevel;
        for (int32_t y = 99; y <= 102; ++y) {
            for (int32_t x = 49; x <= 51; ++x)
                level.setBlockState(x, y, 9, BlockState("minecraft:dirt"));
        }
        ServerActor *cow = nullptr;
        const float dealt = hitCow(arena, "minecraft:fireball", 50.5f, cow);
        require(dealt >= 6.0f, "a ghast fireball's impact dealt less than 6: " + std::to_string(dealt));

        ServerActor &fireball = launch(arena, "minecraft:fireball", Vector3f(50.5f, 100.4f, 4.5f));
        ServerActor *held = &fireball;
        for (int32_t tick = 0; tick < 20 && !held->getProjectileData().mHeldAfterHit; ++tick)
            arena.mOwner.tickActors();
        require(held->getProjectileData().mHeldAfterHit, "the ghast fireball did not stop to explode");
        held->setDimension(DimensionType::Nether);
        require(!held->getLevelEntity() && held->getProjectileData().mHeldAfterHit, "detach cleared the pending impact");
        held->moveToLevel(level);
        require(held->getProjectileData().mHeldAfterHit, "reattaching the projectile dropped its pending impact");
        arena.mOwner.tickActors();
        int32_t dirt = 0;
        for (int32_t y = 99; y <= 102; ++y) {
            for (int32_t x = 49; x <= 51; ++x)
                dirt += level.getBlockState(x, y, 9).mName == "minecraft:dirt" ? 1 : 0;
        }
        require(dirt < 12, "the ghast fireball's explosion broke nothing");
    }

    bool strike(Arena &arena, ServerActor &projectile, const Vector3f &position, Actor &target) {
        ProjectileHit hit;
        hit.mPosition = position;
        hit.mTarget = &target;
        return ProjectileHitSystem::strike(arena.mOwner, projectile, hit);
    }

    void splashPotions(Arena &arena) {
        struct ExpectedPotion {
            int32_t mAux;
            MobEffectId mEffect;
            int32_t mTicks;
            int32_t mAmplifier;
        };
        const ExpectedPotion cases[] = {
                {42, MobEffectId::Slowness, 400, 3},
                {43, MobEffectId::WindCharged, 3600, 0},
                {45, MobEffectId::Oozing, 3600, 0},
                {46, MobEffectId::Infested, 3600, 0},
        };
        const Vector3f position(8.5f, 100.0f, -20.5f);
        ServerActor &cow = arena.spawn("minecraft:cow", position);
        for (const ExpectedPotion &expected: cases) {
            auto &bottle = dynamic_cast<PotionActor &>(arena.spawn("minecraft:splash_potion", position));
            bottle.setPotionId(expected.mAux);
            require(strike(arena, bottle, position, cow), "the splash potion did not break");
            const MobEffectInstance *effect = cow.getEffect(expected.mEffect);
            require(effect && effect->mDuration == expected.mTicks && effect->mAmplifier == expected.mAmplifier,
                    "incorrect effect from a direct splash of potion " + std::to_string(expected.mAux));
            arena.mOwner.removeActor(bottle.getUniqueId());
        }
        cow.removeEffect(MobEffectId::Infested);
        ServerActor &arrow = arena.spawn("minecraft:arrow", position);
        arrow.setMotion(Vector3f(0.0f, 0.0f, 1.0f));
        arrow.getProjectileData().mPotionId = 46;
        strike(arena, arrow, position, cow);
        const MobEffectInstance *infested = cow.getEffect(MobEffectId::Infested);
        require(infested && infested->mDuration == 450, "the tipped arrow lost its infestation effect");
        arena.mOwner.removeActor(arrow.getUniqueId());
        arena.mOwner.removeActor(cow.getUniqueId());
    }

    // a thrown trident has its own death message, still a projectile hit; an arrow keeps the arrow message
    void tridentDeathMessage(Arena &arena) {
        auto *cow = dynamic_cast<MobActor *>(&arena.spawn("minecraft:cow", Vector3f(80.5f, 100.0f, 6.5f)));
        require(cow != nullptr, "the cow is no mob");
        ServerActor &trident = arena.spawn("minecraft:thrown_trident", Vector3f(80.5f, 100.4f, 5.5f));
        require(dynamic_cast<ThrownTridentActor *>(&trident) != nullptr, "no thrown trident class");
        strike(arena, trident, Vector3f(80.5f, 100.4f, 6.2f), *cow);
        require(cow->getLastHurtSource().mDeathMessageKey == "death.attack.trident",
                "a trident hit gave " + cow->getLastHurtSource().mDeathMessageKey);
        require(cow->getLastHurtSource().mCause == "projectile", "a trident hit lost the projectile cause");

        auto *other = dynamic_cast<MobActor *>(&arena.spawn("minecraft:cow", Vector3f(84.5f, 100.0f, 6.5f)));
        ServerActor &arrow = arena.spawn("minecraft:arrow", Vector3f(84.5f, 100.4f, 5.5f));
        arrow.setMotion(Vector3f(0.0f, 0.0f, 3.0f));
        strike(arena, arrow, Vector3f(84.5f, 100.4f, 6.2f), *other);
        require(other->getLastHurtSource().mDeathMessageKey == "death.attack.arrow",
                "an arrow hit gave " + other->getLastHurtSource().mDeathMessageKey);
    }

    ServerActor &shoot(Arena &arena, const char *identifier, const Vector3f &from, float speed) {
        ServerActor &projectile = arena.spawn(identifier, from);
        projectile.setMotion(Vector3f(0.0f, 0.0f, speed));
        return projectile;
    }

    // no tick passes before a projectile can hit
    void pointBlank(Arena &arena) {
        for (int32_t y = 99; y <= 102; ++y)
            arena.mLevel->setBlockState(60, y, 2, BlockState("minecraft:stone"));
        ServerActor &arrow = shoot(arena, "minecraft:arrow", Vector3f(60.5f, 100.5f, 1.0f), 3.0f);
        arena.mOwner.tickActors();
        require(arrow.getProjectileData().mStuck && std::fabs(arrow.getPosition().z - 2.0f) < 0.001f,
                "an arrow shot a block away from a wall went through it, z " + std::to_string(arrow.getPosition().z));
    }

    // a level of piercing hurts the actor behind too, then the arrow is used up
    void piercing(Arena &arena) {
        ServerActor &near = arena.spawn("minecraft:cow", Vector3f(64.5f, 100.0f, 4.5f));
        ServerActor &behind = arena.spawn("minecraft:cow", Vector3f(64.5f, 100.0f, 6.5f));
        const float health = near.getHealth();
        ServerActor &arrow = shoot(arena, "minecraft:arrow", Vector3f(64.5f, 100.5f, 3.9f), 2.2f);
        arrow.setPiercing(1);
        const int64_t id = arrow.getUniqueId();
        arena.mOwner.tickActors();
        // the speed of 2.2 times 2, rounded up
        require(health - near.getHealth() == 5.0f && health - behind.getHealth() == 5.0f,
                "a piercing arrow dealt " + std::to_string(health - near.getHealth()) + " and "
                        + std::to_string(health - behind.getHealth()));
        require(!arena.alive(id), "a piercing arrow outlived its two hits");
    }

    // 8 whatever its speed, once; the trident stays and drops
    void tridentDamage(Arena &arena) {
        ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(68.5f, 100.0f, 4.5f));
        const float health = cow.getHealth();
        ServerActor &trident = shoot(arena, "minecraft:thrown_trident", Vector3f(68.5f, 100.5f, 3.9f), 2.5f);
        const int64_t id = trident.getUniqueId();
        arena.mOwner.tickActors();
        require(health - cow.getHealth() == 8.0f, "a trident dealt " + std::to_string(health - cow.getHealth()));
        require(arena.alive(id), "a trident was used up by its hit");
        require(std::fabs(trident.getMotion().z) < 0.1f, "a trident flew on through the cow");
        arena.mOwner.tickActors();
        require(health - cow.getHealth() == 8.0f, "a trident hurt the cow twice");
    }

    void thrownImpaling(Arena &arena) {
        Level &level = *arena.mLevel;
        level.setRainingState(false);
        const auto damage = [&](int32_t x, bool wet, int32_t enchantment) {
            if (wet)
                level.setBlock(Vector3i(x, 100, 8), BlockState("minecraft:water"), true);
            ServerActor &cow = arena.spawn("minecraft:cow", Vector3f((float) x + 0.5f, 100.0f, 8.5f));
            cow.setMaxHealth(30.0f);
            cow.setHealth(30.0f);
            ServerActor &trident = arena.spawn("minecraft:thrown_trident", Vector3f((float) x + 0.5f, 100.0f, 7.5f));
            trident.getProjectileData().mImpalingLevel = enchantment;
            strike(arena, trident, cow.getPosition(), cow);
            arena.mOwner.removeActor(trident.getUniqueId());
            return 30.0f - cow.getHealth();
        };

        require(damage(96, true, 0) == 8.0f, "a plain thrown trident changed damage underwater");
        require(damage(97, true, 2) == 13.0f, "a thrown Impaling II trident did not add five in water");
        require(damage(98, false, 2) == 8.0f, "a thrown Impaling II trident added damage against a dry target");
    }

    void channelingRod(Arena &arena) {
        Level &level = *arena.mLevel;
        level.setThunderingState(false);
        level.getChunk(3, 0).setBiome(BiomeIds::PLAINS);
        const auto strikeRod = [&](int32_t x, const char *name, bool enchanted, bool raining, bool roofed) {
            level.setRainingState(raining);
            BlockState rod(name);
            rod.mStates.putInt("facing_direction", 1);
            rod.mStates.putByte("powered_bit", 0);
            level.setBlock(Vector3i(x, 100, 8), BlockState("minecraft:stone"), true);
            level.setBlock(Vector3i(x, 101, 8), rod, true);
            if (roofed)
                level.setBlock(Vector3i(x, 104, 8), BlockState("minecraft:stone"), true);

            ServerActor &trident = arena.spawn("minecraft:thrown_trident", Vector3f((float) x + 0.5f, 103.0f, 8.5f));
            trident.getProjectileComponent().mLightning = enchanted;
            trident.setMotion(Vector3f(0.0f, -2.0f, 0.0f));
            const int64_t tridentId = trident.getUniqueId();
            arena.mOwner.tickActors();
            const ServerActor *planted = arena.mOwner.getActor(tridentId);
            require(planted != nullptr && planted->getProjectileData().mStuck, "the trident missed the rod");
            arena.mOwner.removeActor(tridentId);
            return level.getBlockState(x, 101, 8);
        };

        const BlockState hit = strikeRod(48, "minecraft:exposed_lightning_rod", true, true, false);
        require(hit.mName == "minecraft:lightning_rod" && hit.mStates.getByte("powered_bit", 0) != 0,
                "ordinary rain did not let Channeling power and scrape the rod");
        const BlockState waxed = strikeRod(52, "minecraft:waxed_oxidized_lightning_rod", true, true, false);
        require(waxed.mName == "minecraft:waxed_oxidized_lightning_rod" && waxed.mStates.getByte("powered_bit", 0) != 0,
                "Channeling did not power the waxed rod without changing its oxidation");
        require(strikeRod(56, "minecraft:lightning_rod", false, true, false).mStates.getByte("powered_bit", 0) == 0,
                "an unenchanted trident powered a rod");
        level.setThunderingState(true);
        require(strikeRod(60, "minecraft:lightning_rod", true, true, true).mStates.getByte("powered_bit", 0) == 0,
                "Channeling powered a covered rod");
        require(strikeRod(61, "minecraft:lightning_rod", true, true, false).mStates.getByte("powered_bit", 0) != 0,
                "Channeling did not power an exposed rod in a thunderstorm");
        level.setThunderingState(false);
        require(strikeRod(63, "minecraft:lightning_rod", true, false, false).mStates.getByte("powered_bit", 0) == 0,
                "Channeling powered a rod in clear weather");
    }

    // an arrow that hurts nobody is thrown back
    void arrowBounces(Arena &arena) {
        const Vector3f standing(72.5f, 100.0f, 4.5f);
        ServerActor &cow = arena.spawn("minecraft:cow", standing);
        shoot(arena, "minecraft:arrow", Vector3f(72.5f, 100.5f, 3.9f), 1.0f);
        arena.mOwner.tickActors();
        const float health = cow.getHealth();
        cow.setPosition(standing);
        cow.setMotion(Vector3f());
        ServerActor &second = shoot(arena, "minecraft:arrow", Vector3f(72.5f, 100.5f, 3.9f), 1.0f);
        const int64_t id = second.getUniqueId();
        arena.mOwner.tickActors();
        require(cow.getHealth() == health, "a second arrow as strong hurt the cow in its window");
        require(arena.alive(id) && second.getMotion().z < 0.0f, "an arrow that did not hurt was not thrown back");
        arena.mOwner.removeActor(id);
    }

    // away from who sent it, and not from the side of the body it hits
    void pushesAwayFromTheShooter(Arena &arena) {
        const auto pushed = [&](const char *identifier, bool owned, bool scripted) {
            ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(-60.5f, 100.0f, 6.5f));
            ServerActor &shooter = arena.spawn("minecraft:cow", Vector3f(-50.5f, 100.0f, 6.5f));
            ServerActor &projectile = launch(arena, identifier, Vector3f(-60.3f, 100.4f, 3.5f));
            if (owned)
                projectile.setOwnerUniqueId(shooter.getUniqueId());
            projectile.getProjectileData().mShotByScript = scripted;
            cow.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            cow.setPosition(Vector3f(-60.5f, 100.0f, 6.5f));
            const int64_t id = projectile.getUniqueId();
            ProjectileHit hit;
            hit.mPosition = projectile.getPosition();
            hit.mTarget = &cow;
            ProjectileHitSystem::strike(arena.mOwner, projectile, hit);
            const Vector3f motion = cow.getMotion();
            arena.mOwner.removeActor(cow.getUniqueId());
            arena.mOwner.removeActor(shooter.getUniqueId());
            if (arena.alive(id))
                arena.mOwner.removeActor(id);
            return motion;
        };
        for (const char *identifier: {"minecraft:arrow", "minecraft:snowball", "minecraft:egg"}) {
            const Vector3f motion = pushed(identifier, true, false);
            require(motion.x < -0.39f && std::fabs(motion.z) < 0.05f,
                    std::string(identifier) + " did not push away from who sent it");
        }
        require(pushed("minecraft:arrow", false, false).z > 0.2f, "an arrow nobody shot pushed the wrong way");
        require(pushed("minecraft:snowball", true, true).z > 0.2f, "a snowball a script shot pushed as a thrown one");
    }

    void llamaSpit(Arena &arena) {
        ServerActor *cow = nullptr;
        const float dealt = hitCow(arena, "minecraft:llama_spit", 20.5f, cow, 101.4f);
        require(dealt == 1.0f, "llama spit did not deal 1, dealt " + std::to_string(dealt));
    }

    void shulkerBullet(Arena &arena) {
        ServerActor *cow = nullptr;
        const float dealt = hitCow(arena, "minecraft:shulker_bullet", 30.5f, cow, 100.9f);
        require(dealt == 4.0f, "a shulker bullet did not deal 4, dealt " + std::to_string(dealt));
        require(cow->hasEffect(MobEffectId::Levitation), "a shulker bullet did not make the cow levitate");
    }

    void breezeWindCharge(Arena &arena) {
        ServerActor *cow = nullptr;
        const float dealt = hitCow(arena, "minecraft:breeze_wind_charge_projectile", -30.5f, cow);
        require(dealt == 1.0f, "a breeze wind charge did not deal 1, dealt " + std::to_string(dealt));
    }

    // power_multiplier 1.3 by the speed, rounded up: 2 at its launch speed, 1 once it slowed under 10/13
    void iceBall(Arena &arena) {
        ServerActor *cow = nullptr;
        const float slow = hitCow(arena, "minecraft:ice_ball", 40.5f, cow, 101.4f);
        require(slow == 1.0f, "a slow ice ball did not deal 1, dealt " + std::to_string(slow));

        ServerActor &fast = arena.spawn("minecraft:cow", Vector3f(-40.5f, 100.0f, 6.5f));
        const float before = fast.getHealth();
        ServerActor &ball = launch(arena, "minecraft:ice_ball", Vector3f(-40.5f, 100.4f, 5.0f));
        ball.setMotion(Vector3f(0.0f, 0.0f, 1.5f));
        const int64_t id = ball.getUniqueId();
        const Vector3f standing = fast.getPosition();
        for (int32_t tick = 0; tick < 5 && arena.alive(id); ++tick) {
            fast.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            fast.setPosition(standing);
            arena.mOwner.tickActors();
        }
        require(before - fast.getHealth() == 2.0f,
                "an ice ball at launch speed did not deal 2, dealt " + std::to_string(before - fast.getHealth()));
    }

    void evocationFangs(Arena &arena) {
        ServerActor &summoner = arena.spawn("minecraft:evocation_illager", Vector3f(10.5f, 100.0f, -20.5f));
        ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(10.5f, 100.0f, -10.5f));
        ServerActor &vex = arena.spawn("minecraft:vex", Vector3f(10.5f, 100.0f, -10.5f));
        vex.setOwnerUniqueId(summoner.getUniqueId());
        const float cowBefore = cow.getHealth();
        const float vexBefore = vex.getHealth();

        ServerActor &fang = arena.spawn("minecraft:evocation_fang", Vector3f(10.5f, 100.0f, -10.5f));
        require(dynamic_cast<EvocationFangActor *>(&fang) != nullptr, "the fang has no class of its own");
        require(!fang.isProjectile(), "the fang flies like a projectile");
        fang.setOwnerUniqueId(summoner.getUniqueId());
        fang.setLimitedLife(EvocationFangActor::LIFESPAN_TICKS);
        const int64_t id = fang.getUniqueId();

        arena.mOwner.tickActors();
        require(cow.getHealth() == cowBefore, "the fang bit before its warmup");
        arena.mOwner.tickActors();
        require(cowBefore - cow.getHealth() == EvocationFangActor::BITE_DAMAGE,
                "the fang did not bite the cow for 6, dealt " + std::to_string(cowBefore - cow.getHealth()));
        require(vex.getHealth() == vexBefore, "the fang bit its summoner's vex");
        for (int32_t tick = 0; tick < 4; ++tick)
            arena.mOwner.tickActors();
        require(cowBefore - cow.getHealth() == EvocationFangActor::BITE_DAMAGE, "the fang bit more than once");
        for (int32_t tick = 0; tick < 30 && arena.alive(id); ++tick)
            arena.mOwner.tickActors();
        require(!arena.alive(id), "the fang outlived its life");
    }

    float distance(const Vector3f &a, const Vector3f &b) {
        const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    DefinitionProjectileActor &definitionProjectile(Arena &arena, const char *identifier, const Vector3f &at) {
        ServerActor &actor = arena.spawn(identifier, at);
        actor.setProjectile(true);
        actor.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        auto *projectile = dynamic_cast<DefinitionProjectileActor *>(&actor);
        require(projectile != nullptr, std::string(identifier) + " has no definition handling");
        return *projectile;
    }

    // a shulker bullet weaves its way to a cow six blocks off and lands on it
    void shulkerHoming(Arena &arena) {
        Level &level = *arena.mLevel;
        for (int32_t x = 38; x <= 42; ++x) {
            for (int32_t z = -36; z <= -24; ++z)
                level.setBlockState(x, 99, z, BlockState("minecraft:stone"));
        }
        // the shooter stays out of the way: a leg drawn at random may fly back past the start
        ServerActor &shulker = arena.spawn("minecraft:cow", Vector3f(20.5f, 100.0f, -45.5f));
        ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(40.5f, 100.0f, -25.5f));
        const float before = cow.getHealth();
        DefinitionProjectileActor &bullet =
                definitionProjectile(arena, "minecraft:shulker_bullet", Vector3f(40.5f, 101.0f, -33.5f));
        bullet.setOwnerUniqueId(shulker.getUniqueId());
        bullet.launchAt(arena.mOwner, shulker, cow);
        const auto *homing = bullet.getHoming();
        require(homing != nullptr && homing->mTargetId == cow.getUniqueId(), "the bullet had no initial target");
        const int32_t steps = homing->mFlightSteps;
        {
            Level temporary("Homing transfer", 1);
            temporary.setWorldId(level.getWorldId());
            bullet.moveToLevel(temporary);
        }
        require(!bullet.getLevelEntity(), "destroying the temporary level kept the bullet attached");
        bullet.moveToLevel(level);
        require(bullet.getHoming() == homing
                        && homing->mTargetId == cow.getUniqueId() && homing->mFlightSteps == steps,
                "reattaching the bullet restarted its flight leg");
        const int64_t id = bullet.getUniqueId();
        // most bullets land in 40 ticks; lined up with the cow on two axes, the next leg is random and can fly the
        // other way: 1 in 250 takes over 300 ticks, 2400 leave a miss under 1e-8
        for (int32_t tick = 0; tick < 2400 && arena.alive(id); ++tick)
            arena.mOwner.tickActors();
        require(!arena.alive(id), "the shulker bullet never reached the cow");
        require(cow.hasEffect(MobEffectId::Levitation),
                "the shulker bullet did not home onto the cow, dealt " + std::to_string(before - cow.getHealth()));
    }

    // its target gone, the bullet falls instead of flying on
    void shulkerTargetLost(Arena &arena) {
        ServerActor &shulker = arena.spawn("minecraft:cow", Vector3f(-40.5f, 100.0f, -35.5f));
        ServerActor &cow = arena.spawn("minecraft:cow", Vector3f(-40.5f, 100.0f, -20.5f));
        DefinitionProjectileActor &bullet =
                definitionProjectile(arena, "minecraft:shulker_bullet", Vector3f(-40.5f, 110.0f, -33.5f));
        bullet.launchAt(arena.mOwner, shulker, cow);
        arena.mOwner.removeActor(cow.getUniqueId());
        const float startY = bullet.getPosition().y;
        for (int32_t tick = 0; tick < 5; ++tick)
            arena.mOwner.tickActors();
        require(bullet.getMotion().y < -0.15f, "a bullet without a target does not fall, motion y "
                                                       + std::to_string(bullet.getMotion().y));
        require(bullet.getPosition().y < startY, "a bullet without a target did not drop");
    }

    // a homing bullet no one aimed falls 0.04 a tick, without the definition's inertia and gravity
    void shulkerUnaimed(Arena &arena) {
        DefinitionProjectileActor &bullet = definitionProjectile(arena, "minecraft:shulker_bullet",
                                                                 Vector3f(-20.5f, 110.0f, -10.5f));
        for (int32_t tick = 0; tick < 2; ++tick) {
            bullet.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            arena.mOwner.tickActors();
        }
        bullet.setMotion(Vector3f(0.0f, 0.0f, 0.5f));
        arena.mOwner.tickActors();
        const Vector3f motion = bullet.getMotion();
        require(distance(motion, Vector3f(0.0f, -0.04f, 0.5f)) < 1.0e-6f,
                "an unaimed shulker bullet did not fall like a homing one, motion " + std::to_string(motion.x) + " "
                        + std::to_string(motion.y) + " " + std::to_string(motion.z));
        arena.mOwner.removeActor(bullet.getUniqueId());
    }

    // a breeze sends a snowball back from where it met it, its new motion slowed and pulled down that same tick
    void breezeReflects(Arena &arena) {
        ServerActor &breeze = arena.spawn("minecraft:breeze", Vector3f(-30.5f, 100.0f, 30.5f));
        const Vector3f standing = breeze.getPosition();
        ServerActor &snowball = launch(arena, "minecraft:snowball", Vector3f(-30.5f, 100.9f, 26.5f));
        const float gravity = snowball.getProjectileComponent().mGravity;
        const float inertia = snowball.getProjectileComponent().mInertia;
        const int64_t id = snowball.getUniqueId();
        Vector3f before = snowball.getMotion();
        for (int32_t tick = 0; tick < 20 && arena.alive(id) && snowball.getMotion().z > 0.0f; ++tick) {
            before = snowball.getMotion();
            breeze.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            breeze.setPosition(standing);
            arena.mOwner.tickActors();
        }
        require(arena.alive(id) && snowball.getMotion().z < 0.0f, "the breeze did not send the snowball back");
        require(snowball.getPosition().z < standing.z, "the reflected snowball went on through the breeze");
        const Vector3f after = snowball.getMotion();
        const float kept = std::sqrt(after.x * after.x + after.z * after.z);
        const float expected = std::sqrt(before.x * before.x + before.z * before.z) * 0.5f * inertia;
        require(std::fabs(kept - expected) < 1.0e-4f,
                "the reflected motion was not slowed by inertia: " + std::to_string(kept) + " for "
                        + std::to_string(expected));
        require(std::fabs(after.y - (before.y * 0.5f * inertia - gravity)) < 1.0e-4f,
                "the reflected motion did not fall that tick: " + std::to_string(after.y));
        arena.mOwner.removeActor(id);
    }

    // a punch breaks a shulker bullet
    void shulkerPunched(Arena &arena) {
        ServerActor &attacker = arena.spawn("minecraft:cow", Vector3f(-10.5f, 100.0f, 40.5f));
        DefinitionProjectileActor &bullet =
                definitionProjectile(arena, "minecraft:shulker_bullet", Vector3f(-10.5f, 101.0f, 42.5f));
        const int64_t id = bullet.getUniqueId();
        require(bullet.onMeleeHit(arena.mOwner, attacker), "a punch did nothing to the shulker bullet");
        require(!arena.alive(id), "a punched shulker bullet survived");
    }

    // a punched ghast fireball flies where the attacker looks, now the attacker's
    void fireballReflected(Arena &arena) {
        ServerActor &attacker = arena.spawn("minecraft:cow", Vector3f(10.5f, 100.0f, 40.5f));
        // yaw 90: looking toward -x
        attacker.setRotation(Vector3f(0.0f, 90.0f, 0.0f));
        DefinitionProjectileActor &fireball =
                definitionProjectile(arena, "minecraft:fireball", Vector3f(10.5f, 101.0f, 42.5f));
        fireball.setMotion(Vector3f(0.0f, 0.0f, -0.5f));
        require(fireball.onMeleeHit(arena.mOwner, attacker), "a punch did not reflect the fireball");
        const Vector3f motion = fireball.getMotion();
        require(distance(motion, Vector3f(-1.0f, 0.0f, 0.0f)) < 1.0e-4f,
                "the fireball did not fly where the attacker looks");
        require(fireball.getOwnerUniqueId() == attacker.getUniqueId(), "the reflected fireball kept its owner");
        arena.mOwner.removeActor(fireball.getUniqueId());
    }

    // a fresh wind charge shrugs punches off until reflect_immunity's half second has passed
    void windChargeImmunity(Arena &arena) {
        ServerActor &attacker = arena.spawn("minecraft:cow", Vector3f(20.5f, 100.0f, 40.5f));
        DefinitionProjectileActor &charge =
                definitionProjectile(arena, "minecraft:wind_charge_projectile", Vector3f(20.5f, 110.0f, 42.5f));
        require(!charge.onMeleeHit(arena.mOwner, attacker), "a fresh wind charge was reflected");
        for (int32_t tick = 0; tick < 10; ++tick) {
            charge.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            arena.mOwner.tickActors();
        }
        require(charge.onMeleeHit(arena.mOwner, attacker), "a wind charge past its immunity was not reflected");
        arena.mOwner.removeActor(charge.getUniqueId());
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-impacts-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        Arena arena(directory);
        smallFireball(arena);
        ghastFireball(arena);
        llamaSpit(arena);
        tridentDeathMessage(arena);
        pointBlank(arena);
        piercing(arena);
        tridentDamage(arena);
        thrownImpaling(arena);
        channelingRod(arena);
        arrowBounces(arena);
        pushesAwayFromTheShooter(arena);
        shulkerBullet(arena);
        breezeWindCharge(arena);
        iceBall(arena);
        evocationFangs(arena);
        shulkerHoming(arena);
        shulkerTargetLost(arena);
        shulkerUnaimed(arena);
        shulkerPunched(arena);
        fireballReflected(arena);
        windChargeImmunity(arena);
        breezeReflects(arena);
        splashPotions(arena);
    } catch (const std::exception &error) {
        std::cout << "Projectile impact regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
