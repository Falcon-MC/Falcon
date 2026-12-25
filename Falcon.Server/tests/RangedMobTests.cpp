#include "Network/ServerNetworkHandler.h"
#include "World/Actor/AI/Goal/RangedAttackGoal.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Definition/EntityFilter.h"
#include "World/Actor/Mob/Component/MobShooter.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Projectile/ProjectileActor.h"
#include "World/Actor/Projectile/ProjectileOnHit.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <cmath>
#include <initializer_list>
#include <random>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    bool closeTo(float value, float expected, float tolerance) {
        return std::fabs(value - expected) <= tolerance;
    }

    const json::Value &path(const json::Value *root, std::initializer_list<const char *> keys) {
        const json::Value *value = root;
        for (const char *key: keys) {
            require(value != nullptr, key);
            value = value->get(key);
        }
        require(value != nullptr, "missing definition field");
        return *value;
    }

    void aimPitch() {
        require(MobShooter::aimPitch(10.0f, 0.0f, 1.6f, 0.0f) == 0.0f, "no gravity aims straight");
        // mob_arrow: power 1.6, gravity 0.05, level 10 blocks away
        require(closeTo(MobShooter::aimPitch(10.0f, 0.0f, 1.6f, 0.05f), -5.63f, 0.02f), "low arc at 10 blocks");
        require(MobShooter::aimPitch(10.0f, 2.0f, 1.6f, 0.05f) < MobShooter::aimPitch(10.0f, 0.0f, 1.6f, 0.05f),
                "a higher target needs a steeper arc");
        require(MobShooter::aimPitch(100.0f, 0.0f, 1.6f, 0.05f) == -45.0f, "out of reach shoots 45 degrees up");
    }

    void uncertainty() {
        // mob_arrow uncertainty_base 16, uncertainty_multiplier 4
        require(MobShooter::uncertainty(16.0f, 4.0f, 0) == 16.0f, "peaceful");
        require(MobShooter::uncertainty(16.0f, 4.0f, 1) == 12.0f, "easy");
        require(MobShooter::uncertainty(16.0f, 4.0f, 2) == 8.0f, "normal");
        require(MobShooter::uncertainty(16.0f, 4.0f, 3) == 4.0f, "hard");
        require(MobShooter::uncertainty(1.0f, 4.0f, 3) == 0.0f, "never negative");
    }

    // an empty overworld patch: mobs see each other through air
    struct Field {
        ServerNetworkHandler mOwner{"Ranged mobs", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Field() {
            for (int32_t x = -2; x <= 2; x++) {
                for (int32_t z = -2; z <= 2; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position));
            require(mob != nullptr, identifier);
            return *mob;
        }

        template <typename T>
        std::vector<T *> all() {
            std::vector<T *> found;
            for (auto &entry: mOwner.getActors()) {
                if (T *actor = dynamic_cast<T *>(entry.second.get()))
                    found.push_back(actor);
            }
            return found;
        }
    };

    float speedOf(const ServerActor &actor) {
        const Vector3f motion = actor.getMotion();
        return std::sqrt(motion.x * motion.x + motion.y * motion.y + motion.z * motion.z);
    }

    // 60 tick interval: the first shot lands on tick 62 and the next 61 ticks later
    void attackTimeline() {
        Field field;
        MobActor &skeleton = field.spawn("minecraft:skeleton", Vector3f(0.5f, 64.0f, 0.5f));
        MobActor &pig = field.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 10.5f));
        require(skeleton.setTarget(field.mOwner, pig.getRuntimeId()), "target the pig");

        RangedAttackGoal::Settings settings;
        settings.mAttackRadius = 15.0f;
        settings.mIntervalMinTicks = 60;
        settings.mIntervalMaxTicks = 60;
        RangedAttackGoal goal(settings);
        require(goal.canUse(field.mOwner, skeleton), "a skeleton with a target and a bow shoots");
        goal.start(field.mOwner, skeleton);

        std::vector<int32_t> shots;
        size_t arrows = 0;
        for (int32_t tick = 1; tick <= 130; tick++) {
            goal.tick(field.mOwner, skeleton);
            const size_t now = field.all<ArrowActor>().size();
            if (now != arrows)
                shots.push_back(tick);
            arrows = now;
        }
        require(shots.size() == 2 && shots[0] == 62 && shots[1] == 123, "shots on ticks 62 and 123");
    }

    // a door hides the target from wherever the skeleton stands, also right behind it
    void closedDoorHides() {
        Field field;
        const auto placeDoor = [&](bool open) {
            for (int8_t upper = 0; upper <= 1; upper++) {
                Tag states = Tag::ofCompound();
                states.putString("minecraft:cardinal_direction", "west");
                states.putByte("door_hinge_bit", 0);
                states.putByte("open_bit", open ? 1 : 0);
                states.putByte("upper_block_bit", upper);
                field.mLevel.setBlockState(0, 64 + upper, 3, BlockState("minecraft:wooden_door", states));
            }
        };
        // a pig each time: what a mob saw is kept for the tick
        const auto sees = [&](float z) {
            MobActor &skeleton = field.spawn("minecraft:skeleton", Vector3f(0.5f, 64.0f, z));
            return skeleton.canSee(field.mOwner, field.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 5.5f)));
        };

        placeDoor(false);
        for (int32_t step = 0; step < 12; step++)
            require(!sees(2.6f - 0.05f * (float) step), "the skeleton saw through a closed door");
        placeDoor(true);
        require(sees(2.6f), "an open door hid the target");
    }

    void skeletonArrow() {
        Field field;
        MobActor &skeleton = field.spawn("minecraft:skeleton", Vector3f(0.5f, 64.0f, 0.5f));
        MobActor &pig = field.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 10.5f));
        require(MobShooter::shootAt(field.mOwner, skeleton, pig), "the skeleton shoots");

        const std::vector<ArrowActor *> arrows = field.all<ArrowActor>();
        require(arrows.size() == 1, "one arrow");
        const auto onHit = arrows.front()->getProjectileComponent().mOnHit;
        require(onHit != nullptr && onHit->mImpactDamage.has_value()
                        && onHit->mImpactDamage->mPowerMultiplier == 2.0f
                        && onHit->mImpactDamage->mRandomization
                                   == ProjectileOnHit::DifficultyRandomization::Multiplicative,
                "mob_arrow damage scales with speed by 2 and the difficulty");
        require(arrows.front()->getPosition().z > 1.0f, "spawned a block toward the target");

        // the gaussian spread scales a single shot's speed: average many
        const int32_t shots = 64;
        for (int32_t shot = 1; shot < shots; shot++)
            require(MobShooter::shootAt(field.mOwner, skeleton, pig), "the skeleton shoots again");
        const std::vector<ArrowActor *> volley = field.all<ArrowActor>();
        require(volley.size() == (size_t) shots, "one arrow per shot");
        float total = 0.0f;
        for (const ArrowActor *arrow: volley)
            total += speedOf(*arrow);
        require(closeTo(total / (float) shots, 1.6f, 0.1f), "mob_arrow power 1.6");
    }

    void drownedTrident() {
        Field field;
        MobActor &drowned = field.spawn("minecraft:drowned", Vector3f(0.5f, 64.0f, 0.5f));
        drowned.addComponentGroup("minecraft:ranged_mode");
        MobActor &pig = field.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 8.5f));
        require(MobShooter::shootAt(field.mOwner, drowned, pig), "the drowned throws");

        const std::vector<ThrownTridentActor *> tridents = field.all<ThrownTridentActor>();
        require(tridents.size() == 1, "one trident");
        const auto onHit = tridents.front()->getProjectileComponent().mOnHit;
        require(onHit != nullptr && onHit->mImpactDamage.has_value() && onHit->mImpactDamage->mMinimum == 8.0f
                        && onHit->mImpactDamage->mMaximum == 8.0f && onHit->mImpactDamage->mPowerMultiplier == 0.0f,
                "thrown_trident impact damage 8, whatever its speed");
    }

    // a healthy target out of 8 blocks: the poison entry, aux 25, thrown at the shooter's power 0.75
    void witchPotion() {
        Field field;
        MobActor &witch = field.spawn("minecraft:witch", Vector3f(0.5f, 64.0f, 0.5f));
        MobActor &pig = field.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 5.5f));
        require(MobShooter::shootAt(field.mOwner, witch, pig), "the witch throws");

        const std::vector<PotionActor *> potions = field.all<PotionActor>();
        require(potions.size() == 1, "one splash potion");
        require(potions.front()->getPotionId() == 25, "poison for a healthy target");
        require(closeTo(speedOf(*potions.front()), 0.75f, 0.01f), "the shooter's power wins");
    }

    // is_raider: a raid witch heals a hurt raider (aux 21) and gives a healthy one regeneration (aux 28)
    void witchHealsRaiders() {
        Field field;
        const auto spawnForRaid = [&field](const char *identifier, const Vector3f &position) -> MobActor & {
            const auto forRaid = [](ServerActor &actor) {
                static_cast<MobActor &>(actor).setSpawnEvent("minecraft:spawn_for_raid");
            };
            MobActor *mob =
                    dynamic_cast<MobActor *>(field.mOwner.spawnActor(field.mLevel, identifier, position, forRaid));
            require(mob != nullptr, identifier);
            mob->startDefinition(field.mOwner);
            return *mob;
        };
        MobActor &witch = spawnForRaid("minecraft:witch", Vector3f(0.5f, 64.0f, 0.5f));
        MobActor &vindicator = spawnForRaid("minecraft:vindicator", Vector3f(0.5f, 64.0f, 5.5f));
        MobActor &pig = field.spawn("minecraft:pig", Vector3f(5.5f, 64.0f, 0.5f));
        // the dwellers read their role on their first tick
        field.mOwner.tickActors();

        const std::unique_ptr<json::Value> raider = json::parse(R"({"test": "is_raider", "subject": "other"})");
        require(EntityFilter::test(*raider, field.mOwner, witch, &vindicator), "a raid vindicator is no raider");
        require(!EntityFilter::test(*raider, field.mOwner, witch, &pig), "a pig is a raider");

        const auto thrown = [&field]() {
            const std::vector<PotionActor *> potions = field.all<PotionActor>();
            require(potions.size() == 1, "one splash potion");
            const int32_t id = potions.front()->getPotionId();
            field.mOwner.removeActor(potions.front()->getUniqueId());
            return id;
        };
        vindicator.setHealth(3.0f);
        require(MobShooter::shootAt(field.mOwner, witch, vindicator), "the witch throws at a hurt raider");
        require(thrown() == 21, "no healing for a hurt raider");
        vindicator.setHealth(vindicator.getMaxHealth());
        require(MobShooter::shootAt(field.mOwner, witch, vindicator), "the witch throws at a healthy raider");
        require(thrown() == 28, "no regeneration for a healthy raider");
    }

    void impactDamage() {
        const auto read = [](const char *text) {
            const std::unique_ptr<json::Value> onHit = json::parse(text);
            return ProjectileOnHit::read(*onHit);
        };
        const ProjectileOnHit range = read(R"({"impact_damage": {"damage": {"min": 3, "max": 8}, "knockback": true}})");
        require(range.mImpactDamage.has_value() && range.mImpactDamage->mMinimum == 3.0f
                        && range.mImpactDamage->mMaximum == 8.0f && range.mImpactDamage->mKnockback,
                "a damage range");
        const ProjectileOnHit number = read(R"({"impact_damage": {"damage": 6, "filter": "blaze"}})");
        require(number.mImpactDamage.has_value() && number.mImpactDamage->mMinimum == 6.0f
                        && number.mImpactDamage->mMaximum == 6.0f && !number.mImpactDamage->mKnockback
                        && number.mImpactDamage->mFilter == "minecraft:blaze",
                "a plain number, for one kind of actor");
        require(!read(R"({"impact_damage": null, "remove_on_hit": {}})").mImpactDamage.has_value(),
                "a null impact_damage hurts");
        // seconds in the definition, ticks here
        const ProjectileOnHit cloud = read(R"({"spawn_aoe_cloud": {"duration": 30, "reapplication_delay": 40}})");
        require(cloud.mAoeCloud.has_value() && cloud.mAoeCloud->mDuration == 600
                        && cloud.mAoeCloud->mReapplicationDelay == 40,
                "a cloud of 30 seconds");
    }

    void vanillaDefinitions() {
        EntityDefinitions::initialize();

        const json::Value *arrow = EntityDefinitions::find("minecraft:arrow");
        const json::Value &mobArrow = path(arrow, {"component_groups", "minecraft:mob_arrow", "minecraft:projectile"});
        require(closeTo((float) mobArrow.get("power")->number(), 1.6f, 0.0001f), "mob arrow power");
        require(mobArrow.get("uncertainty_base")->integer() == 16, "mob arrow uncertainty base");

        const json::Value &stray = path(EntityDefinitions::find("minecraft:stray"),
                                        {"components", "minecraft:shooter", "aux_val"});
        require(stray.integer() == 19, "stray shoots slowness arrows");

        const json::Value &bogged = path(
                EntityDefinitions::find("minecraft:bogged"),
                {"component_groups", "minecraft:ranged_attack", "minecraft:shooter", "aux_val"});
        require(bogged.integer() == 26, "bogged shoots poison arrows");

        const json::Value &pillager = path(
                EntityDefinitions::find("minecraft:pillager"),
                {"component_groups", "minecraft:ranged_attack", "minecraft:behavior.ranged_attack", "attack_range",
                 "max"});
        require(pillager.integer() == 8, "pillager attack radius");
    }
}

int main() {
    try {
        aimPitch();
        uncertainty();
        vanillaDefinitions();
        impactDamage();
        closedDoorHides();
        skeletonArrow();
        drownedTrident();
        witchPotion();
        witchHealsRaiders();
        attackTimeline();
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "ranged mob tests passed" << std::endl;
    return 0;
}
