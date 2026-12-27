#include "Core/Math/VectorMath.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "World/Actor/Component/GoalSelectorComponent.h"
#include "World/Actor/Mob/Passive/CowActor.h"
#include "World/Actor/Mob/Passive/SquidActor.h"
#include "Server/ServerPaths.h"
#include "World/Actor/AI/Goal/BehaviorGoals.h"
#include "World/Actor/AI/Goal/FloatGoal.h"
#include "World/Actor/AI/Goal/GoalSelector.h"
#include "World/Actor/AI/Goal/JumpAroundTargetGoal.h"
#include "World/Actor/AI/Goal/JumpToBlockGoal.h"
#include "World/Actor/AI/Goal/LeapAtTargetGoal.h"
#include "World/Actor/AI/Goal/PlayDeadGoal.h"
#include "World/Actor/AI/Goal/SquidGoals.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const int32_t FLOOR_Y = 99;
    const int32_t FIELD_RADIUS = 24;
    // an adult rolls 0.001 a tick: never eating in this long is a one in a billion chance
    const int32_t GRAZING_TICKS = 20000;
    const int32_t POOL_X = 40;
    const int32_t POOL_BOTTOM = 94;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState block(const char *identifier) {
        return VanillaBlocks::fromIdentifier(identifier)->toBlockState();
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Float goal", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getOverworld();

        Arena() {
            for (int32_t x = -2; x <= 3; ++x) {
                for (int32_t z = -2; z <= 2; ++z)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
        }

        void fill(int32_t minX, int32_t minY, int32_t minZ, int32_t maxX, int32_t maxY, int32_t maxZ,
                  const BlockState &state) {
            for (int32_t x = minX; x <= maxX; ++x) {
                for (int32_t y = minY; y <= maxY; ++y) {
                    for (int32_t z = minZ; z <= maxZ; ++z)
                        mLevel.setBlockState(x, y, z, state);
                }
            }
        }

        MobActor &spawn(const char *identifier, const Vector3f &position, const char *event = nullptr) {
            auto *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position,
                    [event](ServerActor &actor) {
                        if (event != nullptr)
                            static_cast<MobActor &>(actor).setSpawnEvent(event);
                    }));
            require(mob != nullptr, std::string(identifier) + " did not spawn");
            mob->startDefinition(mOwner);
            return *mob;
        }

        int32_t count(const std::string &name) {
            int32_t total = 0;
            for (int32_t x = -FIELD_RADIUS; x <= FIELD_RADIUS; ++x) {
                for (int32_t z = -FIELD_RADIUS; z <= FIELD_RADIUS; ++z)
                    total += mLevel.getBlockState(x, FLOOR_Y, z).mName == name ? 1 : 0;
            }
            return total;
        }
    };

    bool sheared(const MobActor &sheep) {
        return sheep.getComponent("minecraft:is_sheared") != nullptr;
    }

    class ControlProbeGoal : public Goal {
    public:
        explicit ControlProbeGoal(GoalControlFlag control) {
            setRequiredControlFlags((uint8_t) control);
        }

        bool canUse(ServerNetworkHandler &owner, MobActor &mob) override {
            (void) owner;
            (void) mob;
            return true;
        }

        void start(ServerNetworkHandler &owner, MobActor &mob) override {
            (void) owner;
            (void) mob;
            mRunning = true;
        }

        void stop(ServerNetworkHandler &owner, MobActor &mob) override {
            (void) owner;
            (void) mob;
            mRunning = false;
        }

        bool mRunning = false;
    };

    void onlyInLiquid() {
        Arena arena;
        arena.fill(-2, FLOOR_Y, -2, 2, FLOOR_Y, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 2, POOL_BOTTOM, -2, POOL_X + 2, POOL_BOTTOM, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 2, POOL_BOTTOM + 1, -2, POOL_X + 2, FLOOR_Y, 2, block("minecraft:water"));
        arena.fill(-20, FLOOR_Y, -20, -16, FLOOR_Y, -16, block("minecraft:stone"));
        arena.fill(-20, FLOOR_Y + 1, -20, -16, FLOOR_Y + 2, -16, block("minecraft:lava"));

        MobActor &sheep = arena.spawn("minecraft:sheep", Vector3f(0.5f, 100.0f, 0.5f), "spawn_adult");
        FloatGoal goal;
        require(!goal.canUse(arena.mOwner, sheep), "the float goal ran on dry land");

        sheep.setPosition(Vector3f((float) POOL_X + 0.5f, 97.0f, 0.5f));
        require(goal.canUse(arena.mOwner, sheep), "the float goal did not run in water");

        sheep.setPosition(Vector3f(-17.5f, 100.0f, -17.5f));
        require(goal.canUse(arena.mOwner, sheep), "the float goal did not run in lava");
    }

    void reservesJumpingInLiquid() {
        Arena arena;
        arena.fill(-2, FLOOR_Y, -2, 2, FLOOR_Y, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 2, POOL_BOTTOM, -2, POOL_X + 2, POOL_BOTTOM, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 2, POOL_BOTTOM + 1, -2, POOL_X + 2, FLOOR_Y, 2, block("minecraft:water"));
        MobActor &sheep = arena.spawn("minecraft:sheep", Vector3f(0.5f, 100.0f, 0.5f), "spawn_adult");

        GoalSelector selector;
        selector.addGoal(0, std::make_unique<FloatGoal>());
        auto move = std::make_unique<ControlProbeGoal>(GoalControlFlag::Move);
        auto jump = std::make_unique<ControlProbeGoal>(GoalControlFlag::Jump);
        const auto &mover = *move;
        const auto &jumper = *jump;
        selector.addGoal(1, std::move(move));
        selector.addGoal(1, std::move(jump));

        selector.tick(arena.mOwner, sheep);
        require(mover.mRunning && jumper.mRunning, "a dry mob reserved the float goal's controls");

        sheep.setPosition(Vector3f((float) POOL_X + 0.5f, 97.0f, 0.5f));
        selector.tick(arena.mOwner, sheep);
        require(mover.mRunning && !jumper.mRunning, "the default float goal did not reserve just the jump");

        sheep.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        selector.tick(arena.mOwner, sheep);
        require(mover.mRunning && jumper.mRunning, "leaving the water did not release the jump");
        selector.stopAll(arena.mOwner, sheep);
    }

    void dismountsSubmergedPassengers() {
        Arena arena;
        arena.fill(POOL_X - 2, POOL_BOTTOM, -2, POOL_X + 2, POOL_BOTTOM, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 2, POOL_BOTTOM + 1, -2, POOL_X + 2, FLOOR_Y, 2, block("minecraft:water"));
        const Vector3f bottom((float) POOL_X + 0.5f, (float) POOL_BOTTOM + 1.0f, 0.5f);
        MobActor &horse = arena.spawn("minecraft:horse", bottom);
        MobActor &rider = arena.spawn("minecraft:chicken", bottom);
        require(RideSystem::mount(arena.mOwner, rider, horse, false), "the fixture's rider did not mount");

        FloatGoal::Settings settings;
        settings.mChance = 0.0f;
        settings.mTicksToDismount = 3;
        FloatGoal goal(settings);
        for (int32_t tick = 0; tick < 3; ++tick)
            goal.tick(arena.mOwner, horse);
        require(horse.hasPassengers(), "a horse let its rider go before its time under water");

        horse.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        goal.tick(arena.mOwner, horse);
        horse.setPosition(bottom);
        for (int32_t tick = 0; tick < 3; ++tick)
            goal.tick(arena.mOwner, horse);
        require(horse.hasPassengers(), "a horse kept its time under water once out of it");
        goal.tick(arena.mOwner, horse);
        require(!horse.hasPassengers() && !rider.isRiding(), "a horse kept its rider under water");
    }

    struct SelectorProbe {
        std::string mName;
        bool mEligible = true;
        bool mCanContinue = true;
        bool mInterruptible = true;
    };

    class SelectorProbeGoal final : public Goal {
    public:
        SelectorProbeGoal(SelectorProbe &probe, std::vector<std::string> &trace, uint8_t mask,
                          Category category = Category::Behavior)
                : Goal(category), mProbe(probe), mTrace(trace) {
            setRequiredControlFlags(mask);
        }

        bool canUse(ServerNetworkHandler &, MobActor &) override {
            mTrace.push_back(mProbe.mName + " select");
            return mProbe.mEligible;
        }

        bool canContinueToUse(ServerNetworkHandler &, MobActor &) override {
            mTrace.push_back(mProbe.mName + " continue");
            return mProbe.mCanContinue;
        }

        bool canBeInterrupted() const override {
            return mProbe.mInterruptible;
        }

        void start(ServerNetworkHandler &, MobActor &) override {
            mTrace.push_back(mProbe.mName + " start");
        }

        void stop(ServerNetworkHandler &, MobActor &) override {
            mTrace.push_back(mProbe.mName + " stop");
        }

        void tick(ServerNetworkHandler &, MobActor &) override {
            mTrace.push_back(mProbe.mName + " tick");
        }

    private:
        SelectorProbe &mProbe;
        std::vector<std::string> &mTrace;
    };

    void selectorRunsTargetThenBehaviorGoals() {
        Arena arena;
        CowActor cow(501, "minecraft:cow");
        std::vector<std::string> trace;
        SelectorProbe movement{"movement"};
        SelectorProbe target{"target"};
        SelectorProbe look{"look"};
        GoalSelector selector;
        selector.addGoal(4, std::make_unique<SelectorProbeGoal>(movement, trace, (uint8_t) GoalControlFlag::Move));
        selector.addGoal(4, std::make_unique<SelectorProbeGoal>(target, trace, (uint8_t) GoalControlFlag::Move,
                                                               Goal::Category::Target));
        selector.addGoal(1, std::make_unique<SelectorProbeGoal>(look, trace, (uint8_t) GoalControlFlag::Look));

        selector.tick(arena.mOwner, cow);
        const std::vector<std::string> expected{"target select", "target start", "target tick", "movement select",
                                                 "look select", "movement start", "movement tick", "look start",
                                                 "look tick"};
        require(trace == expected, "target and behavior phases did not select and execute in insertion order");
    }

    void selectorRevalidatesGoalsBeforeStartingNewOnes(int inactive) {
        Arena arena;
        CowActor cow(501, "minecraft:cow");
        std::vector<std::string> trace;
        SelectorProbe lower{"lower"};
        SelectorProbe higher{"higher", false};
        SelectorProbe unused{"unused", false};
        std::vector<std::string> ignored;
        GoalSelector selector;
        for (int i = 0; i < inactive; ++i)
            selector.addGoal(5, std::make_unique<SelectorProbeGoal>(unused, ignored, 0));
        selector.addGoal(5, std::make_unique<SelectorProbeGoal>(lower, trace, (uint8_t) GoalControlFlag::Move));
        selector.addGoal(0, std::make_unique<SelectorProbeGoal>(higher, trace, (uint8_t) GoalControlFlag::Move));
        selector.tick(arena.mOwner, cow);

        trace.clear();
        higher.mEligible = true;
        selector.tick(arena.mOwner, cow);
        require(trace == std::vector<std::string>{"lower continue", "higher select", "lower stop",
                                                  "higher start", "higher tick"},
                "a later selection did not displace a running goal before the execution pass");

        trace.clear();
        higher.mCanContinue = false;
        selector.tick(arena.mOwner, cow);
        require(trace == std::vector<std::string>{"higher continue", "higher stop", "higher select",
                                                  "higher start", "higher tick"},
                "a stopped goal did not recheck its eligibility in the same selection pass");
    }

    void interruptionCanBlockAcrossMasksAndCategories() {
        Arena arena;
        CowActor cow(501, "minecraft:cow");
        std::vector<std::string> trace;
        SelectorProbe target{"target"};
        SelectorProbe jump{"jump", false, true, false};
        GoalSelector selector;
        selector.addGoal(0, std::make_unique<SelectorProbeGoal>(target, trace, (uint8_t) GoalControlFlag::Target,
                                                               Goal::Category::Target));
        selector.addGoal(5, std::make_unique<SelectorProbeGoal>(jump, trace, 0));
        selector.tick(arena.mOwner, cow);

        trace.clear();
        jump.mEligible = true;
        selector.tick(arena.mOwner, cow);
        require(trace == std::vector<std::string>{"target continue", "target tick", "jump select",
                                                  "target stop", "jump start", "jump tick"},
                "a running goal bypassed cross-category interruption checks");

        trace.clear();
        selector.tick(arena.mOwner, cow);
        require(trace == std::vector<std::string>{"jump continue", "jump tick"},
                "an uninterruptible running goal allowed a higher-priority candidate with a different mask");
    }

    void playingDeadSuspendsTargetGoals() {
        Arena arena;
        MobActor &mob = arena.spawn("minecraft:axolotl", Vector3f(2.5f, 100.0f, 2.5f));
        MobActor &attacker = arena.spawn("minecraft:drowned", Vector3f(3.5f, 100.0f, 2.5f));
        std::vector<std::string> trace;
        SelectorProbe target{"target"};
        GoalSelector selector;
        selector.addGoal(1, std::make_unique<SelectorProbeGoal>(target, trace, (uint8_t) GoalControlFlag::Target,
                                                               Goal::Category::Target));
        PlayDeadGoal::Settings settings;
        settings.mDamageCauses = {"entity_attack"};
        settings.mDuration = 200;
        settings.mForceBelowHealth = 8;
        selector.addGoal(0, std::make_unique<PlayDeadGoal>(std::move(settings)));

        mob.setTarget(arena.mOwner, attacker.getRuntimeId());
        selector.tick(arena.mOwner, mob);
        require(mob.getTarget(arena.mOwner) == &attacker, "the play-dead fixture did not acquire a target");

        trace.clear();
        mob.setHealth(7);
        ActorDamageSource source;
        source.mCause = "entity_attack";
        mob.setLastHurtSource(source);
        mob.onDamaged(arena.mOwner, &attacker);
        selector.tick(arena.mOwner, mob);
        require(mob.getFlags().get(ActorFlag::PlayingDead) && mob.getTarget(arena.mOwner) == nullptr
                        && trace == std::vector<std::string>{"target continue", "target tick", "target stop"},
                "starting play-dead did not clear the target and stop its active goal");

        trace.clear();
        selector.tick(arena.mOwner, mob);
        require(trace.empty(), "a target goal ran while the mob was playing dead");

        selector.stopAll(arena.mOwner, mob);
        selector.tick(arena.mOwner, mob);
        require(trace == std::vector<std::string>{"target select", "target start", "target tick"},
                "target selection did not resume after play-dead stopped");
    }

    void jumpGoalsUseTheirConfiguredControls() {
        const auto move = (uint8_t) GoalControlFlag::Move;
        const auto look = (uint8_t) GoalControlFlag::Look;
        const auto jump = (uint8_t) GoalControlFlag::Jump;
        JumpAroundTargetGoal around({});
        LeapAtTargetGoal leap(0.0f, true);
        JumpToBlockGoal toBlock({});
        // it leaps out of water too, where the float goal holds the jump control, and nothing cuts a leap short
        require(around.getRequiredControlFlags() == (move | look) && !around.canBeInterrupted(),
                "jump-around-target used the wrong default mask or interruption rule");
        require(leap.getRequiredControlFlags() == (move | jump), "leap-at-target used the wrong default mask");
        require(toBlock.getRequiredControlFlags() == 0 && !toBlock.canBeInterrupted(),
                "jump-to-block used the wrong default mask or interruption rule");

        JumpAroundTargetGoal::Settings aroundOverride;
        aroundOverride.mControlFlags = look;
        JumpToBlockGoal::Settings blockOverride;
        blockOverride.mControlFlags = look;
        require(JumpAroundTargetGoal(aroundOverride).getRequiredControlFlags() == look
                        && LeapAtTargetGoal(0.0f, true, look).getRequiredControlFlags() == look
                        && JumpToBlockGoal(blockOverride).getRequiredControlFlags() == look
                        && !JumpToBlockGoal(blockOverride).canBeInterrupted(),
                "a nonzero control override did not replace the authored jump mask");
    }

    struct GoalCalls {
        int32_t mStarts = 0;
        int32_t mStops = 0;
        int32_t mTicks = 0;
        const Goal *mLastTick = nullptr;
    };

    class TransferProbeGoal final : public Goal {
    public:
        TransferProbeGoal(GoalCalls &calls, const json::Value *key) : mCalls(calls), mKey(key) {}

        const json::Value *getRebuildKey() const override {
            return mKey;
        }

        bool canUse(ServerNetworkHandler &, MobActor &) override {
            return true;
        }

        void start(ServerNetworkHandler &, MobActor &) override {
            ++mCalls.mStarts;
        }

        void stop(ServerNetworkHandler &, MobActor &) override {
            ++mCalls.mStops;
        }

        void tick(ServerNetworkHandler &, MobActor &) override {
            ++mCalls.mTicks;
            mCalls.mLastTick = this;
        }

    private:
        GoalCalls &mCalls;
        const json::Value *mKey;
    };

    class TransferProbeCow final : public CowActor {
    public:
        using CowActor::CowActor;

        GoalCalls mCalls;
        bool mRejectTransfer = false;

    protected:
        void registerGoals(GoalSelector &selector) override {
            selector.addGoal(0, std::make_unique<TransferProbeGoal>(mCalls, getDefinition()));
        }

        void _copyComponentsTo(entt::handle destination) const override {
            CowActor::_copyComponentsTo(destination);
            if (mRejectTransfer)
                throw std::runtime_error("probe rejected the candidate");
        }
    };

    void selectorFollowsTheActor() {
        Arena arena;
        TransferProbeCow cow(501, "minecraft:cow");
        cow.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        cow.tick(arena.mOwner);
        require(!cow.getLevelEntity() && cow.mCalls.mStarts == 1, "detached selector did not start a goal");
        const auto *goal = cow.mCalls.mLastTick;
        require(goal != nullptr, "detached selector did not tick its goal");

        cow.mRejectTransfer = true;
        bool rejected = false;
        try {
            cow.moveToLevel(arena.mLevel);
        } catch (const std::runtime_error &) {
            rejected = true;
        }
        require(rejected && !cow.getLevelEntity(), "failed attachment changed actor membership");
        cow.tick(arena.mOwner);
        require(cow.mCalls.mTicks == 2 && cow.mCalls.mLastTick == goal && cow.mCalls.mStarts == 1,
                "failed attachment lost detached goal state");

        cow.mRejectTransfer = false;
        cow.moveToLevel(arena.mLevel);
        const auto original = cow.getLevelEntity();
        const auto *selector = original.get<GoalSelectorComponent>().mSelector.get();
        require(selector != nullptr && original.get<GoalSelectorComponent>().mSelector.use_count() == 1,
                "attached actor retained detached selector ownership");
        {
            Level destination("goal-selector-transfer", 1);
            destination.setWorldId(arena.mLevel.getWorldId());
            cow.moveToLevel(destination);
            require(!original && cow.getLevelEntity().get<GoalSelectorComponent>().mSelector.get() == selector,
                    "transfer changed the selector object");
        }
        require(!cow.getLevelEntity(), "level teardown left a registry handle");
        cow.tick(arena.mOwner);
        cow.moveToLevel(arena.mLevel);
        require(cow.getLevelEntity().get<GoalSelectorComponent>().mSelector.get() == selector,
                "reattachment changed the selector object");

        cow.addComponentGroup("test:unrelated");
        cow.tick(arena.mOwner);
        require(cow.mCalls.mTicks == 4 && cow.mCalls.mLastTick == goal && cow.mCalls.mStarts == 1
                        && cow.mCalls.mStops == 0,
                "membership change or group rebuild restarted the running goal");
        cow.removeBehaviors(arena.mOwner);
        cow.tick(arena.mOwner);
        require(cow.mCalls.mStops == 1 && cow.mCalls.mTicks == 4 && selector->isEmpty(),
                "behavior removal did not stop and clear the selector");
    }

    void selectorUsesTheCurrentPack(const std::filesystem::path &directory) {
        const auto packRoot = directory / "goal-pack";
        std::filesystem::create_directories(packRoot / "entities");
        const auto load = [&](const char *components) {
            std::ofstream(packRoot / "entities" / "test.json")
                << R"({"minecraft:entity":{"description":{"identifier":"test:swimmer"},"components":)"
                << components << "}}";
            BehaviorPack pack;
            pack.mPath = packRoot.string();
            EntityDefinitions::loadPacks({pack});
        };

        load(R"({"minecraft:behavior.float":{"priority":0}})");
        {
            Arena arena;
            CowActor cow(501, "test:swimmer");
            cow.moveToLevel(arena.mLevel);
            cow.tick(arena.mOwner);
            require(cow.getPhysics().mFloatsInLiquid, "pack float goal did not set the buoyancy hint");
            require(cow.getLevelEntity().all_of<GoalSelectorComponent>(), "pack goal had no registry selector");
        }

        load(R"({"minecraft:behavior.float":{"priority":0,"control_flags":["jump"]}})");
        {
            Arena arena;
            arena.fill(-1, 96, -1, 1, 99, 1, block("minecraft:water"));
            CowActor cow(501, "test:swimmer");
            cow.moveToLevel(arena.mLevel);
            cow.setPosition(Vector3f(0.5f, 97.0f, 0.5f));
            GoalSelector selector;
            BehaviorGoals::build(cow, selector);
            auto move = std::make_unique<ControlProbeGoal>(GoalControlFlag::Move);
            auto jump = std::make_unique<ControlProbeGoal>(GoalControlFlag::Jump);
            const auto &mover = *move;
            const auto &jumper = *jump;
            selector.addGoal(1, std::move(move));
            selector.addGoal(1, std::move(jump));
            selector.tick(arena.mOwner, cow);
            require(mover.mRunning && !jumper.mRunning, "the float definition did not replace the default mask");
        }

        load("{}");
        {
            Arena arena;
            CowActor cow(501, "test:swimmer");
            cow.moveToLevel(arena.mLevel);
            cow.tick(arena.mOwner);
            require(!cow.getPhysics().mFloatsInLiquid, "pack replacement inherited the previous buoyancy hint");
            require(!cow.getLevelEntity().all_of<GoalSelectorComponent>(), "empty replacement pack created a selector");
        }
        EntityDefinitions::loadPacks({});
    }

    void grazing() {
        Arena arena;
        arena.fill(-FIELD_RADIUS, FLOOR_Y, -FIELD_RADIUS, FIELD_RADIUS, FLOOR_Y, FIELD_RADIUS,
                   block("minecraft:grass_block"));
        MobActor &sheep = arena.spawn("minecraft:sheep", Vector3f(0.5f, 100.0f, 0.5f), "spawn_adult");
        sheep.fireEvent(arena.mOwner, "minecraft:on_sheared");
        require(sheared(sheep), "the sheep was not sheared");

        for (int32_t tick = 0; tick < GRAZING_TICKS && sheared(sheep); ++tick)
            sheep.tick(arena.mOwner);
        require(!sheared(sheep), "a sheared sheep on grass never grazed its wool back");
        require(arena.count("minecraft:dirt") >= 1, "the grazed grass did not turn to dirt");
    }

    float lengthOf(const Vector3f &vector) {
        return std::sqrt(vector.x * vector.x + vector.y * vector.y + vector.z * vector.z);
    }

    void squidsSwimAlongTheirDirection() {
        Arena arena;
        arena.fill(-2, FLOOR_Y, -2, 2, FLOOR_Y, 2, block("minecraft:stone"));
        arena.fill(POOL_X - 3, POOL_BOTTOM, -3, POOL_X + 3, POOL_BOTTOM, 3, block("minecraft:stone"));
        arena.fill(POOL_X - 3, POOL_BOTTOM + 1, -3, POOL_X + 3, FLOOR_Y, 3, block("minecraft:water"));
        const Vector3f middle((float) POOL_X + 0.5f, 97.0f, 0.5f);
        auto &squid = dynamic_cast<SquidActor &>(arena.spawn("minecraft:squid", middle));
        squid.tick(arena.mOwner);
        squid.tickMovement(arena.mOwner);
        // kept by the squid apart from its rotation: no reset takes back the lean of these first ticks
        const float lean = squid.getRotation().x;

        squid.setPosition(middle);
        squid.setMotion(Vector3f());
        squid.setRotation(Vector3f());
        squid.setSwimDirection(Vector3f(0.1f, 0.0f, 0.0f));
        squid.tickMovement(arena.mOwner);
        require(std::fabs(squid.getMotion().x - 0.022f) < 0.0001f && std::fabs(squid.getMotion().z) < 0.0001f,
                "a squid did not take 22% of its direction a tick");
        require(std::fabs(squid.getRotation().x - (lean + (-90.0f - lean) * 0.1f)) < 0.01f
                        && std::fabs(squid.getRotation().y + 9.0f) < 0.01f,
                "a squid did not turn a tenth of the way to its course");

        SquidIdleGoal idle;
        require(idle.canUse(arena.mOwner, squid), "a squid in water had no direction to choose");
        idle.start(arena.mOwner, squid);
        idle.tick(arena.mOwner, squid);
        require(std::fabs(lengthOf(squid.getSwimDirection()) - 0.025f) < 0.0001f, "a squid idled at another speed");

        squid.setPosition(Vector3f(0.5f, 100.0f, 0.5f));
        squid.setMotion(Vector3f(0.3f, 0.0f, 0.3f));
        squid.tickMovement(arena.mOwner);
        require(squid.getMotion().x == 0.0f && squid.getMotion().z == 0.0f, "a squid on land kept sliding");
        require(!SquidDiveGoal().canUse(arena.mOwner, squid) && SquidOutOfWaterGoal().canUse(arena.mOwner, squid),
                "a squid on the ground aimed down, or did not know it left the water");
    }

    void squidsDriftHeadFirst() {
        const float degrees = 180.0f / 3.14159265f;
        Arena arena;
        arena.fill(POOL_X - 3, POOL_BOTTOM, -3, POOL_X + 3, POOL_BOTTOM, 3, block("minecraft:stone"));
        arena.fill(POOL_X - 3, POOL_BOTTOM + 1, -3, POOL_X + 3, FLOOR_Y, 3, block("minecraft:water"));
        const Vector3f middle((float) POOL_X + 0.5f, 97.0f, 0.5f);
        auto &squid = dynamic_cast<SquidActor &>(arena.spawn("minecraft:squid", middle));
        // its idle goal picks a course on this tick and keeps to it for 200 more: the three below fit in
        squid.tick(arena.mOwner);

        const std::vector<Vector3f> courses{Vector3f(0.02f, 0.0f, 0.015f), Vector3f(-0.015f, -0.02f, 0.0f),
                                            Vector3f(0.012f, 0.016f, -0.015f)};
        for (const Vector3f &course: courses) {
            squid.setPosition(middle);
            squid.setSwimDirection(course);
            for (int32_t tick = 0; tick < 40; ++tick)
                squid.tick(arena.mOwner);
            const Vector3f from = squid.getPosition();
            for (int32_t tick = 0; tick < 20; ++tick)
                squid.tick(arena.mOwner);
            const Vector3f to = squid.getPosition();

            // the water leaves 0.585 of the 0.025 blocks a tick an idle squid aims for
            const Vector3f way(to.x - from.x, to.y - from.y, to.z - from.z);
            require(std::fabs(lengthOf(way) - 0.2926f) < 0.005f, "an idle squid did not drift 0.29 blocks a second");

            const float yaw = -std::atan2(way.x, way.z) * degrees;
            require(std::fabs(VectorMath::wrapDegrees(squid.getRotation().y - yaw)) < 2.0f
                    && std::fabs(VectorMath::wrapDegrees(squid.getBodyRotation() - yaw)) < 2.0f,
                    "a squid did not turn to where it swims");
            // upright at 0, level at -90, head down at -180
            const float pitch = -std::atan2(std::sqrt(way.x * way.x + way.z * way.z), way.y) * degrees;
            require(std::fabs(squid.getRotation().x - pitch) < 2.0f, "a squid did not lean to where it swims");
        }
    }

    void floating() {
        Arena arena;
        arena.fill(POOL_X - 3, POOL_BOTTOM, -3, POOL_X + 3, POOL_BOTTOM, 3, block("minecraft:stone"));
        arena.fill(POOL_X - 3, POOL_BOTTOM + 1, -3, POOL_X + 3, FLOOR_Y, 3, block("minecraft:water"));
        MobActor &sheep = arena.spawn("minecraft:sheep", Vector3f((float) POOL_X + 0.5f, 96.0f, 0.5f), "spawn_adult");

        float highest = 0.0f;
        for (int32_t tick = 0; tick < 200; ++tick) {
            sheep.tick(arena.mOwner);
            if (tick >= 100)
                highest = std::max(highest, sheep.getPosition().y);
        }
        require(highest > 98.5f, "the sheep did not float up to the surface");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-float-goal-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        onlyInLiquid();
        reservesJumpingInLiquid();
        dismountsSubmergedPassengers();
        selectorRunsTargetThenBehaviorGoals();
        selectorRevalidatesGoalsBeforeStartingNewOnes(0);
        // the competing goals straddle the 64-bit running mask
        selectorRevalidatesGoalsBeforeStartingNewOnes(63);
        interruptionCanBlockAcrossMasksAndCategories();
        playingDeadSuspendsTargetGoals();
        jumpGoalsUseTheirConfiguredControls();
        selectorFollowsTheActor();
        selectorUsesTheCurrentPack(directory);
        grazing();
        squidsSwimAlongTheirDirection();
        squidsDriftHeadFirst();
        floating();
        std::cout << "float goal checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
