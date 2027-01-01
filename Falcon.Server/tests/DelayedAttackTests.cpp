#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/AI/Goal/DelayedAttackGoal.h"
#include "World/Actor/AI/Goal/MeleeBoxAttackGoal.h"
#include "World/Actor/AI/Goal/StompAttackGoal.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    // the ravager's: attack_duration 0.75 and hit_delay_pct 0.5
    const int32_t DURATION = 15;
    const int32_t HIT_DELAY = 7;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Delayed attack", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Arena() {
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            for (int32_t x = -8; x < 8; x++) {
                for (int32_t z = -8; z < 8; z++)
                    mLevel.setBlockState(x, 99, z, BlockState("minecraft:stone"));
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            return *mob;
        }
    };

    void swingsThenHits() {
        Arena arena;
        MobActor &ravager = arena.spawn("minecraft:ravager", Vector3f(0.5f, 100.0f, 0.5f));
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(2.5f, 100.0f, 0.5f));
        require(ravager.setTarget(arena.mOwner, villager.getRuntimeId()), "target refused");

        DelayedAttackGoal goal(0.3f, 32.0f, 1.5f, DURATION, HIT_DELAY);
        require(goal.canUse(arena.mOwner, ravager), "a target in range was not attacked");
        goal.start(arena.mOwner, ravager);
        const float health = villager.getHealth();

        goal.tick(arena.mOwner, ravager);
        require(ravager.getFlags().get(ActorFlag::DelayedAttacking), "the swing did not start");
        for (int32_t tick = 1; tick < HIT_DELAY; tick++)
            goal.tick(arena.mOwner, ravager);
        require(villager.getHealth() == health, "the hit landed before hit_delay_pct");
        goal.tick(arena.mOwner, ravager);
        require(villager.getHealth() < health, "the hit did not land at hit_delay_pct");

        for (int32_t tick = HIT_DELAY + 1; tick <= DURATION; tick++)
            goal.tick(arena.mOwner, ravager);
        require(!ravager.getFlags().get(ActorFlag::DelayedAttacking), "the swing outlived attack_duration");

        const float afterHit = villager.getHealth();
        for (int32_t tick = 0; tick < DURATION; tick++)
            goal.tick(arena.mOwner, ravager);
        require(!ravager.getFlags().get(ActorFlag::DelayedAttacking), "a swing started without a pause");
        require(villager.getHealth() == afterHit, "hit again during the pause");
        goal.tick(arena.mOwner, ravager);
        require(ravager.getFlags().get(ActorFlag::DelayedAttacking), "no second swing after the pause");
    }

    // a wide mob reaches further, and only with the target in sight
    void reachGrowsWithTheMob() {
        Arena arena;
        MobActor &ravager = arena.spawn("minecraft:ravager", Vector3f(0.5f, 100.0f, 0.5f));
        MobActor &husk = arena.spawn("minecraft:husk", Vector3f(0.5f, 100.0f, 4.5f));
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(3.5f, 100.0f, 0.5f));
        const float wide = MeleeAttackGoal::reachSquared(arena.mOwner, ravager, villager, 2.0f);
        const float narrow = MeleeAttackGoal::reachSquared(arena.mOwner, husk, villager, 2.0f);
        require(std::abs(narrow - 2.04f) < 0.01f, "a husk does not reach (2 * 0.6)^2 + 0.6");
        require(std::abs(wide - 15.81f) < 0.05f, "a ravager does not reach (2 * 1.95)^2 + 0.6");
    }

    // a polar bear stands up for half its wait, then comes down on its target
    void standsBeforeItStomps() {
        Arena arena;
        const int32_t coolDown = 20;
        MobActor &bear = arena.spawn("minecraft:polar_bear", Vector3f(0.5f, 100.0f, 0.5f));
        // only an angry adult has an attack
        bear.fireEvent(arena.mOwner, "minecraft:ageable_grow_up");
        bear.fireEvent(arena.mOwner, "minecraft:on_anger");
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(2.0f, 100.0f, 0.5f));
        require(bear.setTarget(arena.mOwner, villager.getRuntimeId()), "target refused");
        StompAttackGoal goal(0.3f, 32.0f, coolDown, 2.0f, 2.0f, true);
        goal.start(arena.mOwner, bear);
        const float health = villager.getHealth();

        for (int32_t tick = 1; tick < coolDown / 2; tick++)
            goal.tick(arena.mOwner, bear);
        require(!bear.getFlags().get(ActorFlag::Rearing), "the bear stood up too early");
        goal.tick(arena.mOwner, bear);
        require(bear.getFlags().get(ActorFlag::Rearing), "the bear did not stand up");
        for (int32_t tick = coolDown / 2 + 1; tick < coolDown; tick++)
            goal.tick(arena.mOwner, bear);
        require(villager.getHealth() == health, "the bear hit before its wait was over");
        goal.tick(arena.mOwner, bear);
        require(villager.getHealth() < health, "the bear did not stomp");
        require(!bear.getFlags().get(ActorFlag::Rearing), "the bear stayed up after its stomp");
    }

    // a burning husk lights what it hits for two seconds on normal, but not with a weapon in hand
    int32_t fireAfterHit(const std::string &difficulty, bool armed) {
        Arena arena;
        arena.mOwner.setDifficulty(difficulty);
        MobActor &husk = arena.spawn("minecraft:husk", Vector3f(0.5f, 100.0f, 0.5f));
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(0.5f, 100.0f, 1.3f));
        require(husk.setTarget(arena.mOwner, villager.getRuntimeId()), "target refused");
        husk.setRotation(Vector3f(0.0f, 0.0f, 0.0f));
        husk.getEquipment().setSlot(MobEquipment::MAINHAND,
                                    armed ? arena.mOwner.createItemStack("minecraft:iron_sword", 1) : ItemStack());
        husk.setOnFire();

        MeleeBoxAttackGoal goal(0.3f, 32.0f, 1, 0.8f, 180.0f);
        MeleeAttackGoal::Options options;
        options.mSpreadsFire = true;
        goal.setOptions(options);
        goal.start(arena.mOwner, husk);
        const float health = villager.getHealth();
        for (int32_t tick = 0; tick < 5 && villager.getHealth() == health; tick++)
            goal.tick(arena.mOwner, husk);
        require(villager.getHealth() < health, "the burning husk did not hit");
        return villager.getFireTicks();
    }

    void burningHuskLightsItsTarget() {
        require(fireAfterHit("easy", false) == 0, "an easy husk lit its target");
        require(fireAfterHit("normal", false) == 40, "a normal husk did not light its target for 2 seconds");
        require(fireAfterHit("normal", true) == 0, "an armed husk lit its target");
    }

    void attacksOnce() {
        Arena arena;
        MobActor &husk = arena.spawn("minecraft:husk", Vector3f(0.5f, 100.0f, 0.5f));
        MobActor &villager = arena.spawn("minecraft:villager_v2", Vector3f(0.5f, 100.0f, 1.3f));
        require(husk.setTarget(arena.mOwner, villager.getRuntimeId()), "target refused");
        husk.setRotation(Vector3f(0.0f, 0.0f, 0.0f));

        MeleeBoxAttackGoal goal(0.3f, 32.0f, 1, 0.8f, 180.0f);
        MeleeAttackGoal::Options options;
        options.mAttackOnce = true;
        goal.setOptions(options);
        goal.start(arena.mOwner, husk);
        require(goal.canContinueToUse(arena.mOwner, husk), "the attack ended before it hit");
        const float health = villager.getHealth();
        for (int32_t tick = 0; tick < 5 && villager.getHealth() == health; tick++)
            goal.tick(arena.mOwner, husk);
        require(villager.getHealth() < health, "the husk did not hit");
        require(!goal.canContinueToUse(arena.mOwner, husk), "attack_once went on after a hit");
        require(husk.getTarget(arena.mOwner) == nullptr, "attack_once kept its target");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-delayed-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        swingsThenHits();
        reachGrowsWithTheMob();
        standsBeforeItStomps();
        burningHuskLightsItsTarget();
        attacksOnce();
        std::cout << "delayed attack checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
