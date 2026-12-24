#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/Movement/RideControlSystem.h"
#include "World/Actor/RideSystem.h"
#include "World/Actor/Misc/CushionActor.h"
#include "World/Level/World.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "Scripting/BehaviorPackManager.h"
#include "Protocol/Packets/PlayerAuthInputPacket.h"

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
        ActorSize getSize() const override {
            return {1.0f, 1.0f};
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

    static void giveScale(MobActor &mob, float scale) {
        mob.mBoxData->mScale = scale;
    }

    static void rotate(MobActor &mob, float target) {
        RideControlSystem::_applyAirRotation(mob, target);
    }

    static bool dash(ServerNetworkHandler &owner, MobActor &mob, float charge) {
        return RideControlSystem::_tryDash(owner, mob, RideControlType::Ground, charge);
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
            require(mount.getRideControl().mInput.mReceived && mount.getRideControl().mInput.mForward == 0.5f,
                    "the custom mount did not receive its controller's input");

            mount._removePassenger(rider.getUniqueId());
            mount._addPassenger(cushion.getUniqueId());
            require(RideControlSystem::controllerOf(owner, mount) == nullptr,
                    "a non-player passenger was treated as the controller");
            mount.getRideControl().mInput.mReceived = false;
            RideControlSystem::receiveInput(owner, rider, packet);
            require(!mount.getRideControl().mInput.mReceived, "a non-controller steered the mount");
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
            }}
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

        RideControlProbe::giveScale(mount, 2.0f);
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

    void checkMountedCatchup() {
        ServerNetworkHandler owner("Mounted catch-up regression", "", 1);
        World &world = owner.getWorlds().getDefault();
        Level &level = world.getOverworld();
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
        const Vector3f before(0.5f, 256.0f, 0.5f);
        mount.setPosition(before);
        mount.setFireTicks(40);
        auto &control = mount.getRideControl();
        control.mBoostTicks = 4;
        control.mRearingTicks = 3;
        control.mDashCooldownEndTick = owner.getCurrentTick();
        const int32_t lifetime = mount.getLifetimeTicks();

        require(RideControlSystem::catchupMount(owner, rider) == &mount, "preflight required an already queued input");
        require(!RideControlSystem::tickMovementCatchup(owner, mount, rider) && mount.getPosition() == before,
                "a mount without a staged input ran catch-up travel");

        PlayerAuthInputPacket packet;
        packet.mRawMoveVectorY = 1.0f;
        RideControlSystem::receiveInput(owner, rider, packet);
        require(RideControlSystem::tickMovementCatchup(owner, mount, rider), "mounted catch-up rejected eligible input");
        const auto after = mount.getPosition();
        require(!control.mInput.mReceived && after.z > before.z, "catch-up did not consume input and advance travel");
        near(rider.getPosition().y, after.y + 1.1f, "catch-up did not move the rider to the committed seat");
        near(rider.getPosition().z, after.z - 0.2f, "catch-up used the mount's old position for the seat");
        require(control.mBoostTicks == 4 && control.mRearingTicks == 3
                        && control.mDashCooldownEndTick == owner.getCurrentTick()
                        && mount.getLifetimeTicks() == lifetime && mount.getFireTicks() == 40,
                "catch-up advanced world-time timers");
        require(!RideControlSystem::tickMovementCatchup(owner, mount, rider) && mount.getPosition() == after,
                "catch-up reused an already consumed control input");

        RideControlSystem::receiveInput(owner, rider, packet);
        rider.moveToLevel(world.getLevel(DimensionType::Nether));
        require(RideControlSystem::catchupMount(owner, rider) == nullptr
                        && !RideControlSystem::tickMovementCatchup(owner, mount, rider)
                        && control.mInput.mReceived && mount.getPosition() == after,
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
                                                                  "backwards_movement_modifier": 0.25},
                             "minecraft:flying_speed": {"value": 0.032}},
            "water_camera": {"minecraft:underwater_movement": {"value": 0.02}}
        })");
        RideControlProbe::components(mount, *air, airGroups.get());
        PlayerAuthInputPacket packet;
        packet.mMotionY = 1.0f;
        packet.mRawMoveVectorY = 1.0f;
        const auto step = [&] {
            RideControlSystem::receiveInput(owner, rider, packet);
            require(RideControlSystem::tick(owner, mount), "Controller was not recognized");
        };
        step();
        const float forwardSpeed = mount.getMotion().z;
        require(forwardSpeed > 0.0f, "Forward input produced no movement");
        packet.mRawMoveVectorY = 2.0f;
        step();
        near(mount.getMotion().z, forwardSpeed, "Raw forward input escaped its bound");
        packet.mRawMoveVectorX = 2.0f;
        step();
        const RiderInput &input = mount.getRideControl().mInput;
        near(input.mRawStrafe * input.mRawStrafe + input.mRawForward * input.mRawForward, 1.0f,
             "Diagonal input exceeded unit length");
        packet.mRawMoveVectorX = std::numeric_limits<float>::quiet_NaN();
        packet.mRawMoveVectorY = std::numeric_limits<float>::infinity();
        step();
        near(input.mRawStrafe, 0.0f, "Nonfinite strafe survived validation");
        near(input.mRawForward, 0.0f, "Nonfinite forward survived validation");
        packet.mInteractRotationY = std::numeric_limits<float>::max();
        packet.mInteractRotationX = std::numeric_limits<float>::max();
        step();
        require(std::fabs(input.mYaw) <= 180.0f, "Large finite yaw escaped wrapping");
        near(input.mPitch, 90.0f, "Pitch escaped its bound");
        packet.mInteractRotationY = 0.0f;
        packet.mRawMoveVectorX = 1.0f;
        packet.mRawMoveVectorY = 0.0f;
        packet.mInteractRotationX = 45.0f;
        step();
        near(mount.getMotion().y, 0.0f, "Strafing alone caused vertical travel");
        packet.mRawMoveVectorX = 0.0f;
        packet.mRawMoveVectorY = 1.0f;
        step();
        near(mount.getMotion().z, forwardSpeed * std::sqrt(0.5f), "Pitch did not project forward travel");
        require(mount.getMotion().y < 0.0f, "Looking down did not descend");
        packet.mRawMoveVectorY = -1.0f;
        step();
        require(mount.getMotion().y > 0.0f, "Backward travel did not reverse vertical direction");
        mount.setRotation(Vector3f(0, 0, 0));
        RideControlProbe::rotate(mount, 90.0f);
        near(mount.getRotation().y, 11.34f, "BDS large-angle rotation differs");
        RideControlProbe::rotate(mount, -90.0f);
        require(mount.getRotation().y < 11.34f, "Rotation ignored the latest target");
        mount.setRotation(Vector3f(0, 179.0f, 179.0f));
        RideControlProbe::rotate(mount, -179.0f);
        near(mount.getRotation().y, 179.0f + 2.0f * (43.0f / 90.0f) * 0.7f,
             "Rotation did not take the short path across 180 degrees");
        packet.mInputData = {(int32_t) PlayerAuthInputData::Sprinting, (int32_t) PlayerAuthInputData::StopSprinting};
        step();
        require(!input.mSprinting, "Stop sprinting did not override sprint flags");
        require(!input.mReceived, "Control request was not consumed");
        mount.setMotion(Vector3f(0.2f, 0.3f, 0.4f));
        RideControlSystem::tick(owner, mount);
        near(mount.getMotion().z, 0.4f, "A missing request replayed old controls");

        packet = PlayerAuthInputPacket();
        mount.setRotation(Vector3f(0, 0, 0));
        packet.mRawMoveVectorY = -1.0f;
        mount.addComponentGroup("tuned_camera");
        step();
        near(mount.getMotion().z, -forwardSpeed * 0.5f, "The active camera did not replace speed and backward tuning");
        packet.mRawMoveVectorX = 1.0f;
        packet.mRawMoveVectorY = 0.0f;
        step();
        near(mount.getMotion().x, forwardSpeed * 0.8f, "The malformed strafe modifier did not use its default");
        mount.removeComponentGroup("tuned_camera");
        mount.addComponentGroup("water_camera");
        step();
        near(mount.getMotion().x, 0.02f * 2.4f * 0.97f, "Water control did not use the active underwater speed");

        const auto item = json::parse(R"({
            "minecraft:item_controllable": {"control_items": "stick"},
            "minecraft:movement": {"value": 0.18}
        })");
        const auto itemGroups = json::parse(R"({
            "item_speed": {"minecraft:behavior.controlled_by_player": {"mount_speed_multiplier": 1.5}}
        })");
        mount.removeComponentGroup("water_camera");
        RideControlProbe::components(mount, *item, itemGroups.get());
        ItemStack stick;
        stick.mDefinition = std::make_shared<ItemDefinition>("minecraft:stick", 1, false, Tag());
        stick.mCount = 1;
        rider.getInventory().setItemInHand(std::move(stick));
        mount.addComponentGroup("item_speed");
        mount.getRideControl().mBoostTicks = 2;
        mount.getRideControl().mBoostMultiplier = 2.0f;
        step();
        near(mount.getMotion().z, 0.09f, "Item control did not combine the active speed setting and current boost");
        mount.removeComponentGroup("item_speed");
        mount.setMotion(Vector3f(0, 0, 0));
        step();
        near(mount.getMotion().z, 0.03f, "Removing item speed did not restore its default after the boost expired");

        const auto ground = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.2}})");
        RideControlProbe::components(mount, *ground);
        packet = PlayerAuthInputPacket();
        packet.mMotionY = 1.0f;
        step();
        const float groundForward = mount.getMotion().z;
        mount.setMotion(Vector3f(0, 0, 0));
        packet.mMotionY = 0.0f;
        packet.mMotionX = 1.0f;
        step();
        near(mount.getMotion().x, groundForward * 0.5f, "Ground strafe modifier differs from BDS");
        mount.setMotion(Vector3f(0, 0, 0));
        packet.mMotionX = 0.0f;
        packet.mMotionY = -1.0f;
        step();
        near(mount.getMotion().z, -groundForward * 0.25f, "Ground backward modifier differs from BDS");

        const auto jump = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:can_power_jump":{},"minecraft:horse.jump_strength":{"value":0.7}})");
        RideControlProbe::components(mount, *jump);
        packet = PlayerAuthInputPacket();
        packet.mInputData = {(int32_t) PlayerAuthInputData::JumpDown};
        step();
        require(mount.getRideControl().mJumpChargeTicks == 1, "First held tick was lost");
        for (int i = 0; i < 30; ++i)
            RideControlSystem::tick(owner, mount);
        require(mount.getRideControl().mJumpChargeTicks == 1, "Missing packets increased charge");
        packet.mInputData.clear();
        step();
        require(mount.getMotion().y > 0.0f, "One-tick jump charge was discarded");
        require(mount.getRideControl().mJumpChargeTicks == -1, "Jump charge was not consumed");
        const float shortJump = mount.getMotion().y;
        packet.mInputData = {(int32_t) PlayerAuthInputData::JumpDown};
        for (int tick = 0; tick < 12; ++tick)
            step();
        packet.mInputData.clear();
        step();
        near(mount.getMotion().y / shortJump, (0.8f + 0.2f / 3.0f) / 0.1f,
             "Overheld jump charge did not decay after the tenth tick");


        const auto dash = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.09},"minecraft:dash_action":{"horizontal_momentum":20.0,"vertical_momentum":0.6,"cooldown_time":0.0}})");
        RideControlProbe::components(mount, *dash);
        require(RideControlProbe::dash(owner, mount, 0.5f), "Half-charge dash failed");
        const Vector3f half = mount.getMotion();
        mount.setMotion(Vector3f(0, 0, 0));
        require(RideControlProbe::dash(owner, mount, 1.0f), "Full-charge dash failed");
        const Vector3f full = mount.getMotion();
        near(half.z, full.z * 0.5f, "Horizontal dash charge was nonlinear");
        near(half.y, 0.3f, "Vertical half-charge impulse differs from BDS");
        near(full.z, 1.8f, "Dash did not use the movement attribute");
        near(full.y, 0.6f, "Dash did not use vertical momentum");
        MobEffectInstance effect;
        effect.mId = MobEffectId::JumpBoost;
        effect.mDuration = 100;
        effect.mAmplifier = 1;
        mount.addEffect(effect);
        mount.setMotion(Vector3f(0, 0, 0));
        RideControlProbe::dash(owner, mount, 1.0f);
        near(mount.getMotion().y, 0.72f, "Dash omitted Jump Boost II");
        mount.setOnGround(false);
        require(!RideControlProbe::dash(owner, mount, 1.0f), "Ground dash accepted an airborne release");
        const auto passengerDash = json::parse(
                R"({"minecraft:input_ground_controlled":{},"minecraft:movement":{"value":0.09},"minecraft:dash_action":{"horizontal_momentum":20.0,"vertical_momentum":0.6,"cooldown_time":2.75,"direction":"passenger"}})");
        RideControlProbe::components(mount, *passengerDash);
        mount.getRideControl().mInput.mPitch = 90.0f;
        require(RideControlProbe::dash(owner, mount, 1.0f), "Passenger dash failed");
        near(mount.getMotion().y, -1.8f, "Passenger pitch did not rotate the forward impulse");
        near(mount.getMotion().z, 0.72f, "Passenger pitch did not rotate the upward impulse");
        require(mount.getRideControl().mDashCooldownEndTick == owner.getCurrentTick() + 55,
                "Definition cooldown was not converted to ticks");
        require(!RideControlProbe::dash(owner, mount, 1.0f), "Dash ignored its cooldown");
        RideControlSystem::reset(mount);
        require(!RideControlProbe::dash(owner, mount, 1.0f), "Remount reset the dash cooldown");

        const auto defaultDash = json::parse(R"({
            "minecraft:input_ground_controlled": {},
            "minecraft:movement": {"value": 0.09},
            "minecraft:dash_action": {"cooldown_time": -1}
        })");
        const auto dashGroups = json::parse(R"({
            "invalid_dash": {"minecraft:dash_action": {"direction": false, "cooldown_time": 0}}
        })");
        // Recreate the state after the preceding test of remount persistence.
        mount.getRideControl().mDashCooldownEndTick = -1;
        RideControlProbe::components(mount, *defaultDash, dashGroups.get());
        mount.setRotation(Vector3f(0, 90.0f, 90.0f));
        mount.getRideControl().mInput.mPitch = 90.0f;
        require(RideControlProbe::dash(owner, mount, 1.0f), "The default dash did not release");
        near(mount.getMotion().x, -0.09f, "Missing dash direction did not use entity yaw");
        near(mount.getMotion().y, 0.12f, "The default vertical momentum did not carry Jump Boost");
        require(mount.getRideControl().mDashCooldownEndTick == -1, "Negative dash cooldown was not clamped");

        mount.addComponentGroup("invalid_dash");
        mount.setMotion(Vector3f(0, 0, 0));
        require(RideControlProbe::dash(owner, mount, 1.0f), "The malformed dash lost component presence");
        near(mount.getMotion().z, 0.09f, "A malformed dash direction did not use rider yaw");
        near(mount.getMotion().y, 0.12f, "A malformed dash direction unexpectedly used rider pitch");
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
