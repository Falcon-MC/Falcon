#include "Core/Event/EventBus.h"
#include "Core/Event/LevelEvents.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Item/EnchantmentData.h"
#include "World/Item/ItemEnchantments.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    constexpr int32_t SQUISH_DATA_ID = 24;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void approx(float actual, float expected, const std::string &message) {
        require(std::fabs(actual - expected) < 1.0e-4f,
                message + ": " + std::to_string(actual) + " instead of " + std::to_string(expected));
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Mob travel", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Arena() {
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            fill(63, 63, "minecraft:stone");
        }

        void fill(int32_t minY, int32_t maxY, const char *block) {
            for (int32_t x = -4; x <= 4; x++) {
                for (int32_t y = minY; y <= maxY; y++) {
                    for (int32_t z = -4; z <= 4; z++)
                        mLevel.setBlockState(x, y, z, BlockState(block));
                }
            }
        }

        MobActor &standing(const char *identifier) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, Vector3f(0.5f, 64.0f, 0.5f)));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            mob->startDefinition(mOwner);
            mob->setRotation(Vector3f(0.0f, 0.0f, 0.0f));
            mob->setMotion(Vector3f(0.0f, 0.0f, 0.0f));
            mob->setOnGround(true);
            return *mob;
        }

        // one cow in twenty spawns as a calf, half the size
        MobActor &grownCow() {
            MobActor &cow = standing("minecraft:cow");
            cow.removeComponentGroup("minecraft:cow_baby");
            return cow;
        }
    };

    // yaw 0 faces +z; a positive side goes to the left of it
    void turnsTheWishByTheYaw() {
        Vector3f motion;
        MobTravelSystem::moveRelative(motion, Vector3f(0.0f, 0.0f, 1.0f), 0.1f, 0.0f);
        approx(motion.z, 0.1f, "forward at yaw 0");
        MobTravelSystem::moveRelative(motion, Vector3f(1.0f, 0.0f, 0.0f), 0.1f, 0.0f);
        approx(motion.x, 0.1f, "left at yaw 0");

        motion = Vector3f();
        MobTravelSystem::moveRelative(motion, Vector3f(0.0f, 0.0f, 1.0f), 0.1f, 90.0f);
        approx(motion.x, -0.1f, "forward at yaw 90");
        approx(motion.z, 0.0f, "no drift at yaw 90");

        // a wish longer than 1 only gives the direction, a tiny one nothing
        motion = Vector3f();
        MobTravelSystem::moveRelative(motion, Vector3f(0.0f, 4.0f, 3.0f), 0.1f, 0.0f);
        approx(motion.y, 0.08f, "the rise of a long wish");
        approx(motion.z, 0.06f, "the advance of a long wish");
        motion = Vector3f();
        MobTravelSystem::moveRelative(motion, Vector3f(0.0f, 0.0f, 0.009f), 1.0f, 0.0f);
        require(motion == Vector3f(), "a tiny wish moved the mob");
    }

    // 0.98 x 0.25 x 0.25 a tick, 0.6 x 0.91 of it kept after the move
    void walksAtTheAskedSpeed() {
        Arena arena;
        MobActor &cow = arena.standing("minecraft:cow");
        cow.setTravelSpeed(0.25f);
        cow.tickMovement(arena.mOwner);
        approx(cow.getPosition().z, 0.56125f, "the first step");
        approx(cow.getMotion().z, 0.0334425f, "the speed the ground leaves");
        approx(cow.getMotion().y, -0.0784f, "gravity after the move");
        approx(cow.getLocalMoveVelocity().z, 0.245f, "the wish after one tick");

        float before = cow.getPosition().z;
        for (int32_t tick = 0; tick < 15; tick++) {
            before = cow.getPosition().z;
            cow.setTravelSpeed(0.25f);
            cow.tickMovement(arena.mOwner);
        }
        approx(cow.getPosition().z - before, 0.06125f / 0.454f, "the settled step");
    }

    void slowsOnSoulSand() {
        Arena arena;
        MobActor &cow = arena.standing("minecraft:cow");
        cow.setTravelSpeed(0.25f);
        approx(MobTravelSystem::groundSpeed(arena.mLevel, cow), 0.25f, "the speed on stone");
        arena.fill(63, 63, "minecraft:soul_sand");
        approx(MobTravelSystem::groundSpeed(arena.mLevel, cow), 0.25f * 0.543991f, "the speed on soul sand");
    }

    void jumpsFromTheGround() {
        Arena arena;
        MobActor &cow = arena.standing("minecraft:cow");
        cow.getJumpControl().jump();
        cow.getJumpControl().tick(arena.mOwner, cow);
        require(cow.isJumping() && cow.getMotion().y == 0.0f, "the control jumped by itself");
        cow.tickMovement(arena.mOwner);
        approx(cow.getPosition().y, 64.42f, "the height of the first jump tick");
        approx(cow.getMotion().y, 0.3332f, "the speed after the first jump tick");

        cow.getJumpControl().jump();
        cow.getJumpControl().tick(arena.mOwner, cow);
        cow.tickMovement(arena.mOwner);
        approx(cow.getPosition().y, 64.7532f, "a second jump asked in the air");

        arena.fill(63, 63, "minecraft:honey_block");
        MobActor &stuck = arena.standing("minecraft:cow");
        stuck.getJumpControl().jump();
        stuck.getJumpControl().tick(arena.mOwner, stuck);
        stuck.tickMovement(arena.mOwner);
        approx(stuck.getPosition().y, 64.252f, "a jump from honey");
    }

    // it comes back up at the speed it fell, less the gravity of the 61% of the tick left and 2% of drag
    void bouncesOnSlime() {
        Arena arena;
        arena.fill(63, 63, "minecraft:slime");
        MobActor &cow = arena.standing("minecraft:cow");
        cow.setPosition(Vector3f(0.5f, 64.2f, 0.5f));
        cow.setOnGround(false);
        cow.setMotion(Vector3f(0.0f, -0.5f, 0.0f));
        cow.tickMovement(arena.mOwner);
        approx(cow.getPosition().y, 64.0f, "the landing on slime");
        approx(cow.getMotion().y, 0.442016f, "the bounce");

        cow.setPosition(Vector3f(0.5f, 64.2f, 0.5f));
        cow.setMotion(Vector3f(0.0f, -0.5f, 0.0f));
        cow.getFlags().set(ActorFlag::Sneaking, true);
        cow.tickMovement(arena.mOwner);
        approx(cow.getMotion().y, -0.0784f, "the landing of a sneaking mob on slime");
    }

    void readsTheEnchantmentsOfItsBoots() {
        Arena arena;
        MobActor &zombie = arena.standing("minecraft:zombie");
        ItemStack boots = arena.mOwner.createItemStack("minecraft:iron_boots", 1);
        ItemEnchantments::write(boots, {{EnchantmentIds::SOUL_SPEED, 1}, {EnchantmentIds::DEPTH_STRIDER, 3}});
        zombie.getEquipment().setSlot(MobEquipment::FEET, boots);
        zombie.setTravelSpeed(0.25f);
        arena.fill(63, 63, "minecraft:soul_sand");
        approx(MobTravelSystem::groundSpeed(arena.mLevel, zombie), 0.25f, "the speed on soul sand with soul speed");
        zombie.tickMovement(arena.mOwner);
        require(zombie.getMovementModifierScale() == 1.0f, "a zombie standing still gained speed from its boots");
        zombie.getFlags().set(ActorFlag::Moving, true);
        zombie.tickMovement(arena.mOwner);
        approx(zombie.getMovementSpeed() * zombie.getMovementModifierScale() - zombie.getMovementSpeed(), 0.0405f,
               "what soul speed adds to the movement attribute");
        zombie.setPosition(Vector3f(0.5f, 64.0f, 0.5f));
        zombie.setMotion(Vector3f());
        zombie.setTravelSpeed(0.25f);

        // off the ground, half way from 0.02 to the asked speed and from a drag of 0.8 to the ground's 0.546
        arena.fill(40, 70, "minecraft:water");
        zombie.setOnGround(false);
        zombie.tickMovement(arena.mOwner);
        approx(zombie.getPosition().z, 0.5f + 0.245f * 0.135f, "a step in water with depth strider");
        approx(zombie.getMotion().z, 0.245f * 0.135f * 0.673f, "the speed water leaves with depth strider");
    }

    void holdsARearingHorse() {
        Arena arena;
        MobActor &horse = arena.standing("minecraft:horse");
        horse.setMotion(Vector3f(0.1f, 0.0f, 0.0f));
        horse.getFlags().set(ActorFlag::Rearing, true);
        horse.tickMovement(arena.mOwner);
        require(horse.getPosition() == Vector3f(0.5f, 64.0f, 0.5f) && horse.getMotion() == Vector3f(),
                "a rearing horse kept moving");

        horse.setPosition(Vector3f(0.5f, 66.0f, 0.5f));
        horse.setOnGround(false);
        horse.tickMovement(arena.mOwner);
        horse.tickMovement(arena.mOwner);
        require(horse.getPosition().y < 66.0f, "a rearing horse hung in the air");
    }

    void keepsASleeperWhereItLies() {
        Arena arena;
        MobActor &villager = arena.standing("minecraft:villager_v2");
        villager.setPosition(Vector3f(0.5f, 64.5f, 0.5f));
        villager.setOnGround(false);
        villager.getFlags().set(ActorFlag::Sleeping, true);
        villager.tickMovement(arena.mOwner);
        villager.tickMovement(arena.mOwner);
        require(villager.getPosition() == Vector3f(0.5f, 64.5f, 0.5f), "a sleeping villager fell off its bed");

        villager.getFlags().set(ActorFlag::Sleeping, false);
        villager.tickMovement(arena.mOwner);
        villager.tickMovement(arena.mOwner);
        require(villager.getPosition().y < 64.5f, "a villager that woke up hung in the air");
    }

    void stepsLowerFromHoney() {
        Arena arena;
        MobActor &camel = arena.standing("minecraft:camel");
        camel.tick(arena.mOwner);
        approx(camel.getPhysics().mStepHeight, 1.5625f, "the step of a camel on stone");
        arena.fill(63, 63, "minecraft:honey_block");
        camel.setPosition(Vector3f(0.5f, 64.0f, 0.5f));
        camel.setOnGround(true);
        camel.tick(arena.mOwner);
        approx(camel.getPhysics().mStepHeight, 0.5625f, "the step of a camel on honey");
    }

    void tellsItsStepsToFarViewers() {
        Arena arena;
        MobActor &cow = arena.standing("minecraft:cow");
        arena.mLevel.setBlockState(0, 64, 1,
                                   VanillaBlocks::fromIdentifier("minecraft:smooth_stone_slab")->toBlockState());
        cow.markMovementSynced();
        cow.setMotion(Vector3f(0.0f, 0.0f, 0.3f));
        cow.tickMovement(arena.mOwner);
        require(cow.getPosition().y > 64.4f && cow.hasAutoStepped(), "a step climbed was not noted");
        cow.markMovementSynced();
        require(!cow.hasAutoStepped(), "a step stayed noted once its move was sent");
    }

    // the byte sent to the viewers this tick, -1 when nothing is
    int32_t sentByte(ServerActor &actor, int32_t id) {
        EntityDataMap changes;
        actor.takeChangedData(changes);
        for (const EntityDataEntry &entry: changes.mEntries) {
            if (entry.mId == id)
                return entry.mByteValue;
        }
        return -1;
    }

    void drawsTheHopsOfARabbit() {
        Arena arena;
        MobActor &rabbit = arena.standing("minecraft:rabbit");
        rabbit.removeBehaviors(arena.mOwner);
        rabbit.startHopAnimation(5);
        require(sentByte(rabbit, ActorFlags::JUMP_DURATION_DATA_ID) == 5, "a hop did not tell its viewers");
        for (int32_t tick = 0; tick < 5; tick++)
            rabbit.tick(arena.mOwner);
        require(sentByte(rabbit, ActorFlags::JUMP_DURATION_DATA_ID) == -1, "a hop ended too soon");
        rabbit.tick(arena.mOwner);
        require(sentByte(rabbit, ActorFlags::JUMP_DURATION_DATA_ID) == 0, "the end of a hop was not told");
    }

    void tellsWhenASlimeHops() {
        Arena arena;
        MobActor &slime = arena.standing("minecraft:slime");
        slime.removeBehaviors(arena.mOwner);
        slime.setPosition(Vector3f(0.5f, 64.05f, 0.5f));
        slime.setOnGround(false);
        slime.tick(arena.mOwner);
        slime.tick(arena.mOwner);
        require(slime.isOnGround() && sentByte(slime, SQUISH_DATA_ID) == 1,
                "a slime landed without telling its viewers");
        slime.tick(arena.mOwner);
        require(sentByte(slime, SQUISH_DATA_ID) == -1, "a slime at rest kept telling it landed");
        slime.setMotion(Vector3f(0.0f, 0.42f, 0.0f));
        slime.tick(arena.mOwner);
        require(sentByte(slime, SQUISH_DATA_ID) == 2, "a slime took off without telling its viewers");
    }

    // 0.8 kept and 0.02 pulled a tick: 0.1 at the end; asking to jump lifts by 0.04
    void sinksAndFloatsInWater() {
        Arena arena;
        arena.fill(40, 70, "minecraft:water");
        MobActor &cow = arena.standing("minecraft:cow");
        cow.setOnGround(false);
        for (int32_t tick = 0; tick < 50; tick++)
            cow.tickMovement(arena.mOwner);
        approx(cow.getMotion().y, -0.1f, "the sinking speed");

        for (int32_t tick = 0; tick < 50; tick++) {
            cow.getJumpControl().jump();
            cow.getJumpControl().tick(arena.mOwner, cow);
            cow.tickMovement(arena.mOwner);
        }
        approx(cow.getMotion().y, 0.06f, "the rising speed after the drag");
    }

    // rounding puts a 0.9 wide box a hair past the face at x = 4: it used to walk on through the wall
    void staysOutOfAWallItLeansOn() {
        Arena arena;
        arena.mLevel.setBlockState(3, 64, 0, BlockState("minecraft:stone"));
        arena.mLevel.setBlockState(3, 65, 0, BlockState("minecraft:stone"));
        MobActor &cow = arena.grownCow();
        cow.setPosition(Vector3f(4.6f, 64.0f, 0.5f));
        for (int32_t tick = 0; tick < 12; tick++) {
            cow.setMotion(Vector3f(-0.2f, 0.0f, 0.0f));
            cow.tickMovement(arena.mOwner);
        }
        approx(cow.getPosition().x, 4.45f, "a cow against a wall");
    }

    // 0.55 deep from the side, 1 from above: the side it is
    void leavesABlockPutOnIt() {
        Arena arena;
        MobActor &cow = arena.grownCow();
        cow.setPosition(Vector3f(0.9f, 64.0f, 0.5f));
        arena.mLevel.setBlockState(0, 64, 0, BlockState("minecraft:stone"));
        cow.tickMovement(arena.mOwner);
        approx(cow.getPosition().x, 1.45f, "a cow pushed out of a block");
        approx(cow.getPosition().y, 64.0f, "the height of a cow pushed out of a block");
    }

    // a fifth of the speed it comes in at; its head under in the same tick, nothing is heard
    void splashesOnceIntoWater() {
        Arena arena;
        std::vector<int32_t> splashes;
        auto &sounds = arena.mOwner.getEventBus().before().mWorldSound;
        const uint32_t listener = sounds.subscribe([&](WorldEffectBeforeEvent &event) {
            const auto *packet = dynamic_cast<const LevelSoundEventPacket *>(&event.mPacket);
            if (packet != nullptr && packet->mSound == LevelSoundEvent::SPLASH)
                splashes.push_back(packet->mExtraData);
        });

        arena.fill(64, 64, "minecraft:water");
        MobActor &cow = arena.grownCow();
        cow.setOnGround(false);
        cow.setMotion(Vector3f(0.0f, -0.5f, 0.0f));
        cow.tickMovement(arena.mOwner);
        require(splashes.size() == 1, "a cow fell into water without a splash");
        require(std::abs(splashes.front() - 1677721) <= 1,
                "a splash of volume " + std::to_string(splashes.front()) + " / 16777215 instead of 0.1");
        cow.tickMovement(arena.mOwner);
        require(splashes.size() == 1, "a cow in the water splashed again");

        arena.fill(64, 70, "minecraft:water");
        MobActor &diver = arena.standing("minecraft:cow");
        diver.setMotion(Vector3f(0.0f, -0.5f, 0.0f));
        diver.tickMovement(arena.mOwner);
        require(splashes.size() == 1, "a cow with its head under water splashed");
        sounds.unsubscribe(listener);
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        turnsTheWishByTheYaw();
        walksAtTheAskedSpeed();
        slowsOnSoulSand();
        jumpsFromTheGround();
        bouncesOnSlime();
        readsTheEnchantmentsOfItsBoots();
        holdsARearingHorse();
        keepsASleeperWhereItLies();
        stepsLowerFromHoney();
        tellsItsStepsToFarViewers();
        drawsTheHopsOfARabbit();
        tellsWhenASlimeHops();
        sinksAndFloatsInWater();
        staysOutOfAWallItLeansOn();
        leavesABlockPutOnIt();
        splashesOnceIntoWater();
    } catch (const std::exception &error) {
        std::clog << "Mob travel regression failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "mob travel checks passed\n";
    return 0;
}
