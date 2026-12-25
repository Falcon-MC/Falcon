#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Component/BoostableComponent.h"
#include "World/Actor/Component/DashCooldownTimerComponent.h"
#include "World/Actor/Component/JumpPendingScaleComponent.h"
#include "World/Actor/Component/VehicleInputIntentComponent.h"
#include "World/Actor/Movement/MobTravelSystem.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Misc/CushionActor.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "Scripting/BehaviorPackManager.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

#include <entt/entity/handle.hpp>
#include <entt/entity/registry.hpp>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
    class TestMount final : public MobActor {
    public:
        explicit TestMount(uint64_t id) : MobActor(id, "test:mount") {}
        ActorCategory getCategory() const override {
            return ActorCategory::Passive;
        }
        // as every mob: the box of its definition, times its scale
        ActorSize getSize() const override {
            return definitionSize({1.0f, 1.0f});
        }
        float getDefaultMaxHealth() const override {
            return 20.0f;
        }
    };

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void near(float actual, float expected, const char *message) {
        require(std::isfinite(actual) && std::fabs(actual - expected) < 0.00001f, message);
    }

    // for what goes through the sine table or wraps an angle
    void about(float actual, float expected, const char *message) {
        require(std::isfinite(actual) && std::fabs(actual - expected) < 0.001f, message);
    }
}

// private access only for component fixtures and isolated system steps
class RideControlProbe {
public:
    static void components(MobActor &mob, const json::Value &definition, const json::Value *groups = nullptr,
                           const json::Value *events = nullptr) {
        const auto packRoot = ServerPaths::getRoot() / "ride-test-pack";
        std::filesystem::create_directories(packRoot / "entities");
        {
            std::ofstream entity(packRoot / "entities" / "mount.json");
            entity << R"({"minecraft:entity":{"description":{"identifier":"test:mount"},"components":)"
                   << json::stringify(definition);
            if (groups != nullptr)
                entity << R"(,"component_groups":)" << json::stringify(*groups);
            if (events != nullptr)
                entity << R"(,"events":)" << json::stringify(*events);
            entity << "}}";
        }
        BehaviorPack pack;
        pack.mPath = packRoot.string();
        EntityDefinitions::loadPacks({pack});
        mob.mDefinitionState->mDefinitionResolved = false;
        mob.mDefinitionState->mComponentsDirty = true;
        RideControlSystem::reset(mob);
        mob.setOnGround(true);
        mob.setMotion(Vector3f(0, 0, 0));
        mob.setRotation(Vector3f(0, 0, 0));
    }

    static bool holdsControlItem(const MobActor &mob, const ServerPlayer &player) {
        return RideControlSystem::_holdsControlItem(mob, player);
    }

    static const VehicleInputIntentComponent *staged(const MobActor &mob) {
        return mob._entity().try_get<VehicleInputIntentComponent>();
    }

    static void unstage(MobActor &mob) {
        mob._entity().remove<VehicleInputIntentComponent>();
    }

    static void ask(MobActor &mob, float scale) {
        mob._entity().emplace_or_replace<JumpPendingScaleComponent>(scale);
    }

    static float pending(const MobActor &mob) {
        const auto *jump = mob._entity().try_get<JumpPendingScaleComponent>();
        return jump == nullptr ? 0.0f : jump->mScale;
    }

    static Vector3f release(Level &level, MobActor &mob) {
        Vector3f motion;
        RideControlSystem::releaseJump(level, mob, MobTravel(), motion);
        return motion;
    }

    static void coolDown(MobActor &mob, int32_t ticks) {
        mob._entity().emplace_or_replace<DashCooldownTimerComponent>(ticks);
    }

    static void endCooldown(MobActor &mob) {
        mob._entity().remove<DashCooldownTimerComponent>();
    }

    static int32_t cooldown(const MobActor &mob) {
        const auto *timer = mob._entity().try_get<DashCooldownTimerComponent>();
        return timer == nullptr ? 0 : timer->mTicks;
    }

    static void boost(MobActor &mob, int32_t duration, float multiplier) {
        mob._entity().emplace_or_replace<BoostableComponent>(0, duration, multiplier);
        mob.getFlags().set(ActorFlag::Sprinting, true);
    }

    static int32_t boostTicks(const MobActor &mob) {
        const auto *boost = mob._entity().try_get<BoostableComponent>();
        return boost == nullptr ? -1 : boost->mTicks;
    }
};

namespace {
    void checkRideControlKinds() {
        ServerNetworkHandler owner("Ride kind regression", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        NetworkIdentifier id;
        ServerPlayer &rider = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        auto mountOwner = std::make_unique<TestMount>(1002);
        TestMount &mount = *mountOwner;
        owner.getActors().emplace(mount.getUniqueId(), std::move(mountOwner));
        auto cushionOwner = std::make_unique<CushionActor>(1003, CushionActor::IDENTIFIER);
        CushionActor &cushion = *cushionOwner;
        owner.getActors().emplace(cushion.getUniqueId(), std::move(cushionOwner));

        for (const bool attached: {false, true}) {
            if (attached) {
                mount.moveToLevel(level);
                rider.moveToLevel(level);
                cushion.moveToLevel(level);
            }

            mount._addPassenger(rider.getUniqueId());
            rider._setVehicleId(mount.getUniqueId());
            require(RideControlSystem::controllerOf(owner, mount) == &rider,
                    "the player controller did not resolve");
            PlayerAuthInputPacket packet;
            packet.mMotionY = 0.5f;
            RideControlSystem::receiveInput(owner, rider, packet);
            require(RideControlProbe::staged(mount) != nullptr && RideControlProbe::staged(mount)->mMove.z == 0.5f,
                    "the custom mount did not receive its controller's input");

            mount._removePassenger(rider.getUniqueId());
            mount._addPassenger(cushion.getUniqueId());
            require(RideControlSystem::controllerOf(owner, mount) == nullptr,
                    "a non-player passenger was treated as the controller");
            RideControlProbe::unstage(mount);
            RideControlSystem::receiveInput(owner, rider, packet);
            require(RideControlProbe::staged(mount) == nullptr, "a non-controller steered the mount");
            mount._removePassenger(cushion.getUniqueId());

            cushion._addPassenger(rider.getUniqueId());
            rider._setVehicleId(cushion.getUniqueId());
            RideControlSystem::receiveInput(owner, rider, packet);
            require(!RideControlSystem::tryBoost(owner, rider), "a non-mob vehicle accepted a boost");
            cushion._removePassenger(rider.getUniqueId());
            rider._setVehicleId(0);
        }
    }

    void checkControlSelectionAndItems() {
        TestMount mount(1010);
        const NetworkIdentifier id;
        ServerPlayer rider(id, 1011);
        const auto base = json::parse(R"({"minecraft:underwater_movement": false})");
        const auto groups = json::parse(R"({
            "camera": {"minecraft:free_camera_controlled": null},
            "ground": {"minecraft:input_ground_controlled": false},
            "missing_items": {"minecraft:item_controllable": null},
            "legacy_items": {"minecraft:item_controllable": {"control_items": [{"item": "minecraft:wool:14"}]}},
            "invalid_items": {"minecraft:item_controllable": {"control_items": false}}
        })");
        RideControlProbe::components(mount, *base, groups.get());

        const auto hold = [&rider](const char *name) {
            ItemStack item;
            item.mDefinition = std::make_shared<ItemDefinition>(name, 1, false, Tag());
            item.mCount = 1;
            rider.getInventory().setItemInHand(std::move(item));
        };
        hold("minecraft:red_wool");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::None
                        && !RideControlProbe::holdsControlItem(mount, rider),
                "underwater movement alone enabled steering or an absent item control accepted an item");

        mount.addComponentGroup("camera");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Water,
                "present malformed camera and underwater components lost their presence semantics");
        mount.addComponentGroup("ground");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Ground, "camera control took priority");
        mount.addComponentGroup("missing_items");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Item
                        && !RideControlProbe::holdsControlItem(mount, rider),
                "a present item component fell through to ground steering or accepted unspecified items");

        mount.addComponentGroup("legacy_items");
        require(RideControlProbe::holdsControlItem(mount, rider), "the legacy item variant was not accepted");
        hold("minecraft:blue_wool");
        require(!RideControlProbe::holdsControlItem(mount, rider), "a different legacy variant was accepted");
        hold("minecraft:red_wool");
        mount.addComponentGroup("invalid_items");
        require(!RideControlProbe::holdsControlItem(mount, rider), "a malformed replacement accepted items");
        mount.removeComponentGroup("invalid_items");
        require(RideControlProbe::holdsControlItem(mount, rider), "removing the replacement lost the previous rule");

        mount.removeComponentGroup("legacy_items");
        mount.removeComponentGroup("missing_items");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Ground, "removal did not restore ground");
        mount.removeComponentGroup("ground");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Water, "removal did not restore camera");
        mount.removeComponentGroup("camera");
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::None, "removed steering stayed active");

        const auto dry = json::parse(R"({"minecraft:free_camera_controlled": {}})");
        RideControlProbe::components(mount, *dry);
        require(RideControlSystem::controlTypeOf(mount) == RideControlType::Air, "dry camera control was not air");
    }

    void checkRideableSeats() {
        ServerNetworkHandler owner("Rideable seats", "", 1);
        World &world = owner.getWorlds().getDefault();
        Level &overworld = world.getOverworld();
        auto mountOwner = std::make_unique<TestMount>(2000);
        auto &mount = *mountOwner;
        owner.getActors().emplace(mount.getUniqueId(), std::move(mountOwner));
        const auto addRider = [&](int64_t id) -> ServerActor & {
            auto actor = std::make_unique<ServerActor>(id, "test:passenger");
            actor->moveToLevel(overworld);
            return *owner.getActors().emplace(id, std::move(actor)).first->second;
        };
        auto &one = addRider(2001);
        auto &two = addRider(2002);

        const auto base = json::parse(R"({
            "minecraft:rideable":{
                "on_rider_enter_event":"test:joined",
                "seats":{"position":[3,4,0], "min_rider_count":99, "max_rider_count":0}
            }
        })");
        const auto groups = json::parse(R"({
            "layout": {"minecraft:rideable":{
                "dismount_mode":"on_top_center", "on_rider_exit_event":"test:left",
                "seats":[
                    {"position":[3,4,0], "max_rider_count":1},
                    {"position":[1,2,-1], "min_rider_count":2, "max_rider_count":2.9},
                    {"position":[0,1]},
                    {"position":[7,8,false], "min_rider_count":2, "max_rider_count":"invalid"}
                ]
            }},
            "big": {"minecraft:scale": {"value": 2}}
        })");
        const auto events = json::parse(R"({
            "test:joined":{"add":{"component_groups":["layout"]}},
            "test:left":{"add":{"component_groups":["left"]}}
        })");
        RideControlProbe::components(mount, *base, groups.get(), events.get());
        mount.moveToLevel(overworld);
        mount.setPosition(Vector3f(10.0f, 64.0f, 20.0f));

        near(mount.getSeatOffset(5, 2).x, 3.0f, "a singular seat was filtered by its index or rider bounds");
        require(RideSystem::mount(owner, one, mount, false) && mount.hasComponentGroup("layout"),
                "the enter event did not activate the replacement seat layout");
        near(one.getPosition().x, 13.0f, "an enter event changed the seat before the rider initially mounted");
        require(RideSystem::mount(owner, two, mount, false), "the second rider did not mount");
        near(mount.getSeatOffset(0, 1).x, 3.0f, "the one-rider seat was skipped at its maximum");
        near(mount.getSeatOffset(0, 2).x, 1.0f, "seat selection missed the inclusive two-rider range");
        near(mount.getSeatOffset(0, 3).x, 0.0f, "fractional rider maximum did not truncate");
        near(mount.getSeatOffset(1, 2).y, 0.0f, "a malformed seat did not retain its fallback slot");
        near(mount.getSeatOffset(2, 2).x, 7.0f, "a malformed rider maximum did not use the rider count");
        near(mount.getSeatOffset(2, 2).z, 0.0f, "a malformed seat coordinate did not fall back to zero");

        mount.addComponentGroup("big");
        mount.setRotation(Vector3f(0.0f, 90.0f, 0.0f));
        RideSystem::syncPassengerPositions(owner, mount);
        near(one.getPosition().x, 12.0f, "live scale or yaw did not apply to the rider's X position");
        near(one.getPosition().y, 68.0f, "live scale did not apply to the rider's feet height");
        near(one.getPosition().z, 22.0f, "live scale or yaw did not apply to the rider's Z position");
        near(two.getPosition().y, 64.0f, "the second rider did not keep its fallback seat");

        const NetworkIdentifier id;
        ServerPlayer player(id, 2003);
        near(RideSystem::syncedSeatOf(mount, player, 0, 2).y, 4.0f + 1.62f,
             "synced seat did not add the player height after scaling");

        Level &nether = world.getLevel(DimensionType::Nether);
        mount.moveToLevel(nether);
        one.moveToLevel(nether);
        two.moveToLevel(nether);
        mount.setPosition(Vector3f(10.0f, 70.0f, 20.0f));
        RideSystem::syncPassengerPositions(owner, mount);
        near(one.getPosition().y, 74.0f, "transfer lost the active seat layout or scale");
        RideSystem::dismount(owner, two, false);
        require(mount.hasComponentGroup("left"), "the active layout did not fire its exit event");
        near(two.getPosition().y, 72.0f, "top-center dismount did not use scaled height");
    }

    // a seat that limits its rider turns a mob with the vehicle, and says so in the rider's data
    void checkSeatRotation() {
        ServerNetworkHandler owner("Seat rotation", "", 1);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        auto mountOwner = std::make_unique<TestMount>(2100);
        TestMount &mount = *mountOwner;
        owner.getActors().emplace(mount.getUniqueId(), std::move(mountOwner));
        auto riderOwner = std::make_unique<TestMount>(2101);
        TestMount &rider = *riderOwner;
        owner.getActors().emplace(rider.getUniqueId(), std::move(riderOwner));
        const auto definition = json::parse(R"({"minecraft:rideable":{"seats":[
            {"position":[0,1,0], "lock_rider_rotation":10, "rotate_rider_by":"query.has_any_family('player') ? 0 : -90"}
        ]}})");
        RideControlProbe::components(mount, *definition);
        mount.moveToLevel(level);
        rider.moveToLevel(level);
        mount.setRotation(Vector3f(0.0f, 120.0f, 120.0f));
        require(RideSystem::mount(owner, rider, mount, false), "the mob did not mount");
        rider.setRotation(Vector3f(0.0f, 0.0f, 90.0f));
        RideSystem::syncPassengerPositions(owner, mount);
        near(rider.getRotation().y, 30.0f, "the rider does not face where its seat does");
        near(rider.getRotation().z, 40.0f, "the head of the rider left the limit of its seat");

        EntityDataMap metadata;
        RideSystem::appendSeatData(owner, rider, metadata);
        const auto entryOf = [&metadata](int32_t id) {
            for (const EntityDataEntry &entry: metadata.mEntries) {
                if (entry.mId == id)
                    return entry;
            }
            return EntityDataEntry();
        };
        require(entryOf(57).mByteValue == 1 && entryOf(59).mByteValue == 1, "the seat data misses the lock or the turn");
        near(entryOf(58).mFloatValue, 10.0f, "the seat data has another limit");
        near(entryOf(60).mFloatValue, -90.0f, "the seat data has another turn");
        near(entryOf(56).mVector3fValue.y, 1.0f, "the seat data has another place");
    }

    void checkMountedCatchup() {
        ServerNetworkHandler owner("Mounted catch-up regression", "", 1);
        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        NetworkIdentifier id;
        ServerPlayer &rider = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        rider.getAttributes() = ActorAttributes::createPlayerDefaults();
        rider.setLoginState(ServerPlayer::LoginState::Spawned);
        rider.moveToLevel(level);
        auto mountOwner = std::make_unique<TestMount>(1002);
        TestMount &mount = *mountOwner;
        mount.getAttributes() = ActorAttributes::createActorDefaults();
        mount.moveToLevel(level);
        mount._addPassenger(rider.getUniqueId());
        rider._setVehicleId(mount.getUniqueId());
        owner.getActors().emplace(mount.getUniqueId(), std::move(mountOwner));

        const auto definition = json::parse(
                R"({"minecraft:free_camera_controlled":{},"minecraft:flying_speed":{"value":0.016},)"
                R"("minecraft:rideable":{"seats":{"position":[0.0,1.1,-0.2]}}})");
        RideControlProbe::components(mount, *definition);
        const Vector3f before(8.5f, 256.0f, 8.5f);
        mount.setPosition(before);
        mount.setFireTicks(40);
        RideControlProbe::boost(mount, 4, 1.0f);
        RideControlProbe::coolDown(mount, 5);
        const int32_t lifetime = mount.getLifetimeTicks();

        require(RideControlSystem::catchupMount(owner, rider) == &mount, "preflight required an already queued input");
        require(!RideControlSystem::tickMovementCatchup(owner, mount, rider) && mount.getPosition() == before,
                "a mount without a staged input ran catch-up travel");

        PlayerAuthInputPacket packet;
        packet.mMotionY = 1.0f;
        RideControlSystem::receiveInput(owner, rider, packet);
        require(RideControlSystem::tickMovementCatchup(owner, mount, rider), "mounted catch-up rejected eligible input");
        const auto after = mount.getPosition();
        require(RideControlProbe::staged(mount) == nullptr && after.z > before.z,
                "catch-up did not consume input and advance travel");
        near(rider.getPosition().y, after.y + 1.1f, "catch-up did not move the rider to the committed seat");
        near(rider.getPosition().z, after.z - 0.2f, "catch-up used the mount's old position for the seat");
        require(RideControlProbe::boostTicks(mount) == 0 && RideControlProbe::cooldown(mount) == 5
                        && mount.getLifetimeTicks() == lifetime && mount.getFireTicks() == 40,
                "catch-up advanced world-time timers");
        require(!RideControlSystem::tickMovementCatchup(owner, mount, rider) && mount.getPosition() == after,
                "catch-up reused an already consumed control input");

        RideControlSystem::receiveInput(owner, rider, packet);
        rider.moveToLevel(world.getLevel(DimensionType::Nether));
        require(RideControlSystem::catchupMount(owner, rider) == nullptr
                        && !RideControlSystem::tickMovementCatchup(owner, mount, rider)
                        && RideControlProbe::staged(mount) != nullptr && mount.getPosition() == after,
                "catch-up accepted a staged input after the rider left the mount's level");
    }

    void checkRideControl() {
        ServerNetworkHandler owner("Ride regression", "", 1);
        NetworkIdentifier id;
        ServerPlayer &rider = owner.getPlayers().try_emplace(id, id, 1001).first->second;
        auto mountOwner = std::make_unique<TestMount>(1002);
        TestMount &mount = *mountOwner;
        mount._addPassenger(rider.getUniqueId());
        rider._setVehicleId(mount.getUniqueId());
        owner.getActors().emplace(mount.getUniqueId(), std::move(mountOwner));
        const auto air = json::parse(
                R"({"minecraft:free_camera_controlled":{"strafe_speed_modifier":1.0},"minecraft:flying_speed":{"value":0.016}})");
        RideControlProbe::components(mount, *air);
        const auto seats = json::parse(R"({"minecraft:rideable":{"seats":{"position":[0.0,1.1,-0.2]}}})");
        RideControlProbe::components(mount, *seats);
        const Vector3f riderSeat = RideSystem::syncedSeatOf(mount, rider, 0, 1);
        near(riderSeat.y, 1.1f + 1.62f, "Player seat omitted the player height offset");
        near(riderSeat.z, -0.2f, "Player seat moved horizontally");
        TestMount mobPassenger(1003);
        near(RideSystem::syncedSeatOf(mount, mobPassenger, 0, 1).y, 1.1f, "Mob seat gained a height offset");
        // minecraft:cushion seats its rider at [0, 0.0625, 0] and lets it off on top of its 0.249 tall box
        CushionActor cushion(1004, CushionActor::IDENTIFIER);
        near(RideSystem::syncedSeatOf(cushion, rider, 0, 1).y, 0.0625f + 1.62f, "Cushion seat left the vanilla height");
        near(cushion.getDismountPosition(0, 1).y - cushion.getPosition().y, 0.249f, "Cushion dismount left its top");
        const auto airGroups = json::parse(R"({
            "tuned_camera": {"minecraft:free_camera_controlled": {"strafe_speed_modifier": false,
                                                                  "backwards_movement_modifier": 0.25}},
            "climbing": {"minecraft:vertical_movement_action": {"vertical_velocity": 0.5}}
        })");
        RideControlProbe::components(mount, *air, airGroups.get());
        const Vector3f &intent = mount.getRideControl().mIntent;
        PlayerAuthInputPacket packet;
        const auto step = [&] {
            RideControlSystem::receiveInput(owner, rider, packet);
            require(RideControlSystem::tick(owner, mount), "Controller was not recognized");
        };
        packet.mMotionY = 1.0f;
        step();
        require(intent == Vector3f(0.0f, 0.0f, 1.0f), "Forward input did not ask to go forward");
        packet.mMotionY = 2.0f;
        step();
        near(intent.z, 1.0f, "Forward input escaped its bound");
        packet.mMotionX = 2.0f;
        step();
        near(intent.x * intent.x + intent.z * intent.z, 1.0f, "Diagonal input exceeded unit length");
        packet.mMotionX = std::numeric_limits<float>::quiet_NaN();
        packet.mMotionY = std::numeric_limits<float>::infinity();
        step();
        require(intent == Vector3f(), "Nonfinite input survived validation");
        packet.mRotation = Vector3f(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), 0.0f);
        step();
        require(std::fabs(mount.getRideControl().mRiderYaw) <= 180.0f, "Large finite yaw escaped wrapping");
        near(mount.getRideControl().mRiderPitch, 90.0f, "Pitch escaped its bound");

        packet = PlayerAuthInputPacket();
        packet.mMotionY = 1.0f;
        packet.mRotation = Vector3f(45.0f, 0.0f, 0.0f);
        mount.setMotion(Vector3f(0.0f, -0.1f, 0.0f));
        step();
        about(intent.y, -std::sqrt(0.5f), "Looking down did not descend");
        about(intent.z, std::sqrt(0.5f), "Pitch did not project forward travel");
        mount.setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        step();
        near(intent.z, 1.0f, "Looking down slowed a mount nothing moves down");
        packet.mMotionY = -1.0f;
        step();
        about(intent.y, std::sqrt(0.5f) * 0.5f, "Backward travel did not reverse vertical direction");
        mount.addComponentGroup("tuned_camera");
        packet.mRotation = Vector3f();
        step();
        near(intent.z, -0.25f, "The active camera did not replace the backward tuning");
        packet.mMotionX = 1.0f;
        packet.mMotionY = 0.0f;
        step();
        near(intent.x, 0.4f, "The malformed strafe modifier did not use its default");
        mount.addComponentGroup("climbing");
        packet.mMotionX = 0.0f;
        packet.mInputData = {(int32_t) PlayerAuthInputData::JumpDown};
        step();
        near(intent.y, 0.5f, "Holding the jump did not rise");

        packet = PlayerAuthInputPacket();
        mount.setRotation(Vector3f(0, 0, 0));
        packet.mRotation = Vector3f(0.0f, 90.0f, 0.0f);
        step();
        about(mount.getRotation().y, 11.34f, "BDS large-angle rotation differs");
        mount.setRotation(Vector3f(0, 179.0f, 179.0f));
        packet.mRotation = Vector3f(0.0f, -179.0f, 0.0f);
        step();
        about(mount.getRotation().y, 179.0f + 2.0f * (43.0f / 90.0f) * 0.7f,
              "Rotation did not take the short path across 180 degrees");
        packet = PlayerAuthInputPacket();
        packet.mMotionY = 1.0f;
        step();
        require(RideControlSystem::tick(owner, mount) && intent == Vector3f(), "A missing request replayed old controls");

        const auto item = json::parse(R"({
            "minecraft:item_controllable": {"control_items": "stick"},
            "minecraft:movement": {"value": 0.18}
        })");
        const auto itemGroups = json::parse(R"({
            "item_speed": {"minecraft:behavior.controlled_by_player": {"mount_speed_multiplier": 1.5}}
        })");
        RideControlProbe::components(mount, *item, itemGroups.get());
        ItemStack stick;
        stick.mDefinition = std::make_shared<ItemDefinition>("minecraft:stick", 1, false, Tag());
        stick.mCount = 1;
        rider.getInventory().setItemInHand(std::move(stick));
        step();
        near(intent.z, 0.18f, "Item control did not drive at the movement attribute");
        mount.addComponentGroup("item_speed");
        step();
        near(intent.z, 0.27f, "Item control did not use the active speed setting");
        // the boost adds 1.35 times the attribute, sprinting 30% on top of it
        RideControlProbe::boost(mount, 100, 1.35f);
        step();
        about(intent.z, 0.27f * 2.35f * 1.3f, "A boost did not drive the mount faster");
        RideControlProbe::boost(mount, 0, 1.35f);
        step();
        near(intent.z, 0.27f, "A boost did not end");
        rider.setRotation(Vector3f(0.0f, 90.0f, 90.0f));
        mount.setRotation(Vector3f(0, 0, 0));
        step();
        about(mount.getRotation().y, 5.0f, "An item led mount turned at once");
        rider.setRotation(Vector3f(0.0f, 0.0f, 0.0f));

        const auto ground = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.2}})");
        RideControlProbe::components(mount, *ground);
        packet = PlayerAuthInputPacket();
        packet.mMotionY = 1.0f;
        step();
        near(intent.z, 1.0f, "Ground forward input did not ask to go forward");
        near(mount.getTravelSpeed(), 0.2f, "Ground travel did not use the movement attribute");
        mount.getRideControl().mSteered = true;
        near(RideControlSystem::physicsOf(mount).mAirSpeed, 0.02f, "A ridden mount in the air left its speed");
        packet.mMotionY = 0.0f;
        packet.mMotionX = 1.0f;
        step();
        near(intent.x, 0.5f, "Ground strafe modifier differs from BDS");
        packet.mMotionX = 0.0f;
        packet.mMotionY = -1.0f;
        step();
        near(intent.z, -0.25f, "Ground backward modifier differs from BDS");

        const auto jump = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:can_power_jump":{},"minecraft:horse.jump_strength":{"value":0.7}})");
        RideControlProbe::components(mount, *jump);
        Level &level = owner.getWorlds().getDefault().getOverworld();
        const auto charge = [&](int32_t ticks) {
            packet = PlayerAuthInputPacket();
            for (int32_t tick = 0; tick < 10; ++tick)
                step();
            packet.mInputData = {(int32_t) PlayerAuthInputData::JumpDown};
            for (int32_t tick = 0; tick < ticks; ++tick)
                step();
            packet.mInputData.clear();
        };
        charge(1);
        step();
        near(RideControlProbe::pending(mount), 0.4f, "A tap did not ask for the least jump");
        require(mount.getFlags().get(ActorFlag::Rearing) && !mount.isImmobile(), "The mount did not rear to jump");
        near(RideControlProbe::release(level, mount).y, 0.28f, "A tap did not jump by the jump strength");
        packet.mMotionY = 1.0f;
        step();
        require(intent == Vector3f() && mount.isImmobile(), "A rearing mount walked");
        charge(11);
        packet.mMotionY = 1.0f;
        step();
        near(RideControlProbe::pending(mount), 1.0f, "Ten held ticks are not a full charge");
        const Vector3f leap = RideControlProbe::release(level, mount);
        near(leap.y, 0.7f, "A full jump did not use the jump strength");
        near(leap.z, 0.4f, "A jump going forward did not leap ahead");
        require(RideControlProbe::pending(mount) == 0.0f, "Jump charge was not consumed");
        charge(13);
        for (int i = 0; i < 30; ++i)
            RideControlSystem::tick(owner, mount);
        step();
        near(RideControlProbe::pending(mount), 0.4f + 0.4f * 86.0f / 90.0f,
             "Overheld jump charge did not decay after the tenth tick, or missing packets changed it");
        RideControlSystem::land(mount);
        require(RideControlProbe::pending(mount) == 0.0f && !mount.getFlags().get(ActorFlag::Rearing),
                "Landing kept the jump or the horse on its hind legs");

        const auto dash = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.09},"minecraft:dash_action":{"horizontal_momentum":20.0,"vertical_momentum":0.6,"cooldown_time":0.0}})");
        RideControlProbe::components(mount, *dash);
        const auto dashAt = [&](float scale) {
            RideControlProbe::ask(mount, scale);
            return RideControlProbe::release(level, mount);
        };
        const Vector3f half = dashAt(0.5f);
        const Vector3f full = dashAt(1.0f);
        near(half.z, full.z * 0.5f, "Horizontal dash charge was nonlinear");
        near(half.y, 0.3f, "Vertical half-charge impulse differs from BDS");
        near(full.z, 1.8f, "Dash did not use the movement attribute");
        near(full.y, 0.6f, "Dash did not use vertical momentum");
        MobEffectInstance effect;
        effect.mId = MobEffectId::JumpBoost;
        effect.mDuration = 100;
        effect.mAmplifier = 1;
        mount.addEffect(effect);
        near(dashAt(1.0f).y, 0.72f, "Dash omitted Jump Boost II");
        mount.setOnGround(false);
        require(dashAt(1.0f) == Vector3f() && RideControlProbe::pending(mount) == 1.0f,
                "Ground dash accepted an airborne release, or lost it");
        const auto passengerDash = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.09},"minecraft:dash_action":{"horizontal_momentum":20.0,"vertical_momentum":0.6,"cooldown_time":2.75,"direction":"passenger"}})");
        RideControlProbe::components(mount, *passengerDash);
        mount.getRideControl().mRiderPitch = 90.0f;
        const Vector3f plunge = dashAt(1.0f);
        about(plunge.y, -1.8f, "Passenger pitch did not rotate the forward impulse");
        about(plunge.z, 0.72f, "Passenger pitch did not rotate the upward impulse");
        require(RideControlProbe::cooldown(mount) == 55 && mount.getFlags().get(ActorFlag::HasDashCooldown),
                "Definition cooldown was not converted to ticks");
        require(dashAt(1.0f) == Vector3f(), "Dash ignored its cooldown");
        RideControlSystem::reset(mount);
        require(dashAt(1.0f) == Vector3f(), "Remount reset the dash cooldown");

        const auto defaultDash = json::parse(R"({
            "minecraft:input_ground_controlled": {},
            "minecraft:movement": {"value": 0.09},
            "minecraft:dash_action": {"cooldown_time": -1}
        })");
        const auto dashGroups = json::parse(R"({
            "invalid_dash": {"minecraft:dash_action": {"direction": false, "cooldown_time": 0}}
        })");
        // Recreate the state after the preceding test of remount persistence.
        RideControlProbe::endCooldown(mount);
        RideControlProbe::components(mount, *defaultDash, dashGroups.get());
        mount.setRotation(Vector3f(0, 90.0f, 90.0f));
        mount.getRideControl().mRiderPitch = 90.0f;
        const Vector3f plain = dashAt(1.0f);
        about(plain.x, -0.09f, "Missing dash direction did not use entity yaw");
        near(plain.y, 0.12f, "The default vertical momentum did not carry Jump Boost");
        require(RideControlProbe::cooldown(mount) == 0, "Negative dash cooldown was not clamped");

        mount.addComponentGroup("invalid_dash");
        const Vector3f invalid = dashAt(1.0f);
        near(invalid.z, 0.09f, "A malformed dash direction did not use rider yaw");
        near(invalid.y, 0.12f, "A malformed dash direction unexpectedly used rider pitch");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-ride-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        checkRideControl();
        checkRideControlKinds();
        checkControlSelectionAndItems();
        checkRideableSeats();
        checkSeatRotation();
        checkMountedCatchup();
    } catch (const std::exception &error) {
        std::clog << "Ride control regression failed: " << error.what() << '\n';
        result = 1;
    }
    EntityDefinitions::loadPacks({});
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
