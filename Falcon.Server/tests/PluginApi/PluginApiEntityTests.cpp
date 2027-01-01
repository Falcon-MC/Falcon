#include "PluginApiTestSupport.h"

#include "Protocol/MinecraftPacketIds.h"
#include "Protocol/Packets/AnimateEntityPacket.h"
#include "Protocol/Packets/SetActorMotionPacket.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Mob/MobActor.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::Entity;
        using falcon::Vec3;

        const float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();
        const double INFINITE = std::numeric_limits<double>::infinity();

        uint32_t id(MinecraftPacketIds packet) {
            return (uint32_t) packet;
        }

        void identity(Server &server) {
            const Entity golem = server.spawn("iron_golem", {6.5, 100, 6.5});
            same(golem.type(), std::string("minecraft:iron_golem"), "the type");
            require(golem.valid() && golem.isAlive() && !golem.asPlayer(), "the golem is no live mob");
            const auto found = falcon::Server::entity(golem.runtimeId());
            require(found && found->handle() == golem.handle(), "the golem is not found by its runtime id");
            require(golem.level().handle() == server.world().handle(), "the golem is in another level");
            require(golem.position() == Vec3(6.5, 100, 6.5), "the golem is not where it spawned");

            const Entity body = server.player().entity();
            same(body.type(), std::string("minecraft:player"), "the type of a player");
            same(body.runtimeId(), (uint64_t) 7001, "the runtime id of the player");
            require(body.asPlayer() && body.asPlayer()->handle() == server.player().handle(), "the player was lost");
            near(body.distanceSquared(golem), 4 * 4 + 4 * 4, "the distance");
            near(body.width(), 0.6, "the width of a player");
            near(body.height(), 1.8, "the height of a player");
            const auto &mob = static_cast<const ServerActor &>(Server::actorOf(golem));
            near(golem.width(), mob.getSize().mWidth, "the width of the golem");
            near(golem.height(), mob.getSize().mHeight, "the height of the golem");

            const std::vector<Entity> all = server.world().entities();
            require(all.size() == 2
                            && std::any_of(all.begin(), all.end(),
                                           [&](const Entity &entity) { return entity.handle() == golem.handle(); })
                            && std::any_of(all.begin(), all.end(),
                                           [&](const Entity &entity) { return entity.handle() == body.handle(); }),
                    "the level does not list its two entities");
        }

        void movement(Server &server) {
            const Entity golem = server.spawn("iron_golem", {6.5, 100, 6.5});
            golem.setMotion({0.25, 0.5, -0.125});
            require(golem.motion() == Vec3(0.25, 0.5, -0.125), "the motion did not stay");
            golem.setMotion({INFINITE, 0, 0});
            require(golem.motion() == Vec3(0.25, 0.5, -0.125), "an infinite motion was taken");
            require(golem.applyImpulse({0.25, 0.25, 0.125}) && golem.motion() == Vec3(0.5, 0.75, 0),
                    "the impulse did not add up");
            require(!golem.applyImpulse({0, INFINITE, 0}), "an infinite impulse was taken");
            require(golem.applyKnockback(1, -0.5, 0.25), "the knockback was refused");
            near(golem.motion().x, 0.9, "the knockback along x");
            near(golem.motion().y, 0.25, "the knockback upwards");
            near(golem.motion().z, -0.2, "the knockback along z");
            require(!golem.applyKnockback(std::nan(""), 0, 0), "a knockback that is no number was taken");

            require(golem.setRotation(10, 45) && golem.rotation().x == 10 && golem.rotation().y == 45,
                    "the rotation did not stay");
            require(!golem.setRotation(NOT_A_NUMBER, 0), "a rotation that is no number was taken");
            require(golem.lookAt({6.5, golem.position().y, 16.5}), "the golem does not look");
            near(std::remainder(golem.rotation().y, 360.0), 0, "looking south");
            require(golem.lookAt({-6.5, golem.position().y, 6.5}), "the golem does not look west");
            near(std::remainder(golem.rotation().y - 90.0, 360.0), 0, "looking west");

            golem.teleport({10.5, 101, 3.5});
            require(golem.position() == Vec3(10.5, 101, 3.5), "the golem did not teleport");
            golem.teleport({4.5, 102, 3.5}, server.world());
            require(golem.position() == Vec3(4.5, 102, 3.5), "the golem did not teleport in its level");
            golem.teleport({INFINITE, 102, 3.5});
            require(golem.position() == Vec3(4.5, 102, 3.5), "the golem left the numbers");
            require(golem.teleport({5.5, 100, 5.5}, server.world(), {20, 30, 30}), "the turned teleport was refused");
            require(golem.position() == Vec3(5.5, 100, 5.5) && golem.rotation().x == 20 && golem.rotation().y == 30,
                    "the turned teleport went elsewhere");
            require(!golem.teleport({5.5, 100, 5.5}, server.world(), {std::nan(""), 30, 30}),
                    "a rotation that is no number was taken");

            const Entity body = server.player().entity();
            body.teleport({8.5, 100, 8.5});
            require(body.position() == Vec3(8.5, 100, 8.5), "the player did not teleport");
            body.setMotion({0, 0.5, 0});
            same(server.sent<SetActorMotionPacket>().mRuntimeActorId, (uint64_t) 7001, "the push was sent for another");
            near(server.sent<SetActorMotionPacket>().mMotion.y, 0.5, "the push sent to the player");

            const auto nether = falcon::Server::level(falcon::Dimension::Nether);
            require(nether.has_value(), "there is no nether");
            require(nether->loadChunk(0, 0), "the nether chunk was not loaded");
            require(golem.teleport({4.5, 90, 4.5}, *nether, {0, 0, 0})
                            && golem.level().dimension() == falcon::Dimension::Nether
                            && golem.position() == Vec3(4.5, 90, 4.5),
                    "the golem did not change dimension");
            near(golem.distanceSquared(body), -1, "a distance across dimensions");
        }

        void health(Server &server) {
            const Entity golem = server.spawn("iron_golem", {6.5, 100, 6.5});
            near(golem.health(), 100, "the health of a golem");
            near(golem.maxHealth(), 100, "the maximum of a golem");
            golem.setHealth(40);
            near(golem.health(), 40, "the new health");
            golem.setHealth(4000);
            near(golem.health(), 100, "health past the maximum");
            golem.setHealth(NOT_A_NUMBER);
            near(golem.health(), 100, "health that is no number");
            require(golem.setMaxHealth(60), "the maximum was refused");
            near(golem.maxHealth(), 60, "the new maximum");
            near(golem.health(), 60, "health past the new maximum");
            require(!golem.setMaxHealth(0) && !golem.setMaxHealth(NOT_A_NUMBER), "a bad maximum was taken");

            require(golem.damage(10), "the golem took no damage");
            near(golem.health(), 50, "after 10 damage");
            require(golem.immunityTicks() > 0, "a hit golem is not immune");
            require(!golem.damage(5), "an immune golem was hit by less");
            golem.setImmunityTicks(0);
            same(golem.immunityTicks(), 0, "the cleared immunity");
            const Entity zombie = server.spawn("zombie", {8.5, 100, 6.5});
            require(golem.damage(5, "attack", zombie), "the golem took no damage again");
            near(golem.health(), 45, "after 5 more damage");
            golem.setImmunityTicks(15);
            same(golem.immunityTicks(), 15, "the given immunity");

            golem.setImmunityTicks(0);
            golem.setHealth(20);
            require(!golem.damage(NOT_A_NUMBER) && !golem.damage(-5) && golem.health() == 20,
                    "damage that is no damage changed the health to " + std::to_string(golem.health()));

            golem.setOnFire(100);
            require(golem.isOnFire(), "the golem does not burn");
            golem.extinguish();
            require(!golem.isOnFire(), "the golem still burns");

            golem.kill();
            require(!golem.isAlive(), "the golem lives on");
            zombie.remove();
            server.flush();
            require(!zombie.valid() || !falcon::Server::entity(zombie.runtimeId()), "the removed zombie is there");

            const Entity body = server.player().entity();
            body.setHealth(7);
            near(body.health(), 7, "the health of the player");
            require(server.sentCount(id(MinecraftPacketIds::UpdateAttributes)) > 0,
                    "the client was not told its health");
            require(body.damage(3, "fall") && body.health() == 4, "the player did not fall");
            body.setOnFire(40);
            require(body.isOnFire(), "the player does not burn");
            body.remove();
            server.flush();
            require(falcon::Server::findPlayer("Tester").has_value(), "a player was removed like an entity");
            body.kill();
            require(!body.isAlive() && server.mPlayer.isDead(), "the player lives on");
        }

        // the cause a plugin gives is the one the listeners of the hit hear, for a mob as for a player
        void damageCauses(Server &server) {
            const Entity golem = server.spawn("zombie", {6.5, 100, 6.5});
            const Entity zombie = server.spawn("zombie", {8.5, 100, 6.5});
            std::string cause;
            FalconEntity *attacker = nullptr;
            Watch<falcon::EntityDamageEvent> hit([&](falcon::EntityDamageEvent &event) {
                cause = event.cause();
                attacker = event.attacker() ? event.attacker()->handle() : nullptr;
            });
            require(server.player().entity().damage(1, "fall"), "the player took no damage");
            same(cause, std::string("death.fell.accident.generic"), "the cause given for a player");
            require(golem.damage(1, "fall"), "the golem took no damage");
            same(cause, std::string("death.fell.accident.generic"), "the cause given for a mob");
            golem.setImmunityTicks(0);
            require(golem.damage(1, "", zombie) && attacker == zombie.handle(), "the attacker was lost");
            same(cause, std::string("death.attack.mob"), "the cause of a mob's hit");
            hit.expect(3, "the hits");
        }

        void appearance(Server &server) {
            const Entity pig = server.spawn("pig", {6.5, 100, 6.5});
            pig.setNameTag("Bacon");
            same(pig.nameTag(), std::string("Bacon"), "the name tag");
            pig.setNameTag("");
            same(pig.nameTag(), std::string(), "the cleared name tag");
            same(server.player().entity().nameTag(), std::string("Tester"), "the name of a player");
            require(server.player().setNameTag("Queen"), "the player's tag was refused");
            same(server.player().entity().nameTag(), std::string("Queen"), "the tag over the player");
            same(server.player().name(), std::string("Tester"), "the login name");
            server.player().entity().setNameTag("King");
            same(server.player().entity().nameTag(), std::string("King"), "the tag given to the player's entity");

            require(!pig.isInvisible(), "the pig starts invisible");
            pig.setInvisible(true);
            require(pig.isInvisible(), "the pig is visible");
            pig.setInvisible(false);
            require(!pig.isInvisible(), "the pig stayed invisible");
            server.player().entity().setInvisible(true);
            require(server.player().entity().isInvisible(), "the player is visible");

            server.mOwner.updateActorVisibility();
            server.mSent.clear();
            require(pig.playAnimation("animation.pig.test"), "the animation was refused");
            require(server.player().entity().playAnimation("animation.player.wave"), "the player does not wave");
            require(!pig.playAnimation(""), "an animation without a name was played");
            same(server.sent<AnimateEntityPacket>().mAnimation, std::string("animation.player.wave"),
                 "the animation sent");
            same(server.sentCount(id(MinecraftPacketIds::AnimateEntity)), (size_t) 2, "the animations sent");
        }

        void states(Server &server) {
            using falcon::EntityState;
            const Entity body = server.player().entity();
            require(body.is(EntityState::OnGround), "the player floats");
            for (const EntityState state:
                 {EntityState::Sneaking, EntityState::Sprinting, EntityState::Swimming, EntityState::Gliding,
                  EntityState::InWater, EntityState::Sleeping, EntityState::Climbing, EntityState::Falling,
                  EntityState::Jumping, EntityState::Emoting})
                require(!body.is(state), "a standing player has state " + std::to_string((int) state));
            server.mPlayer.getFlags().set(ActorFlag::Sneaking, true);
            require(body.is(EntityState::Sneaking), "the player does not sneak");
            server.mPlayer.getFlags().set(ActorFlag::Sprinting, true);
            require(body.is(EntityState::Sprinting), "the player does not sprint");
            server.mPlayer.getFlags().set(ActorFlag::Gliding, true);
            require(body.is(EntityState::Gliding), "the player does not glide");
            server.mPlayer.getFlags().set(ActorFlag::Swimming, true);
            require(body.is(EntityState::Swimming), "the player does not swim");
            const Entity pig = server.spawn("pig", {6.5, 100, 6.5});
            server.setBlock({6, 100, 6}, "water");
            require(pig.is(EntityState::InWater), "the pig is not in the water");
            require(!body.is((EntityState) 42), "an unknown state holds");
        }

        void effects(Server &server) {
            using falcon::EffectType;
            for (const Entity &entity: {server.player().entity(), server.spawn("pig", {6.5, 100, 6.5})}) {
                const std::string who = entity.type() + ": ";
                require(entity.addEffect(EffectType::Speed, 200, 1, false), who + "speed was refused");
                const auto speed = entity.effect(EffectType::Speed);
                require(speed && speed->duration == 200 && speed->amplifier == 1 && !speed->showParticles
                                && !speed->ambient,
                        who + "speed came back changed");
                require(entity.addEffect(EffectType::NightVision, falcon::Effect::INFINITE), who + "no endless effect");
                same(entity.effect(EffectType::NightVision)->duration, FALCON_EFFECT_INFINITE, who + "the endless one");
                require(!entity.addEffect(EffectType::Haste, 0) && !entity.addEffect(EffectType::Haste, 20, 256)
                                && !entity.addEffect(EffectType::Haste, 20, -1)
                                && !entity.addEffect((EffectType) 255, 20),
                        who + "a bad effect was added");
                require(entity.effects().size() == 2 && entity.effects()[0].type == EffectType::Speed,
                        who + "the effects are not listed");
                require(entity.hasEffect(EffectType::Speed) && !entity.hasEffect(EffectType::Haste), who + "hasEffect");
                require(entity.removeEffect(EffectType::Speed) && !entity.removeEffect(EffectType::Speed),
                        who + "speed was not removed once");
                entity.clearEffects();
                require(entity.effects().empty(), who + "clearing left effects");
            }
        }

        void attributes(Server &server) {
            for (const Entity &entity: {server.player().entity(), server.spawn("pig", {6.5, 100, 6.5})}) {
                const std::string who = entity.type() + ": ";
                const auto all = entity.attributes();
                require(std::any_of(all.begin(), all.end(),
                                    [](const falcon::Attribute &one) { return one.name == "minecraft:movement"; }),
                        who + "movement is not listed");
                const auto movement = entity.attribute("minecraft:movement");
                require(movement && movement->name == "minecraft:movement" && movement->value > 0
                                && movement->minimum <= movement->value && movement->value <= movement->maximum,
                        who + "movement is out of its bounds");
                require(entity.setAttribute("minecraft:movement", 0.5f)
                                && entity.attribute("minecraft:movement")->value == 0.5f,
                        who + "movement did not change");
                require(!entity.setAttribute("minecraft:movement", -1)
                                && !entity.setAttribute("minecraft:movement", NOT_A_NUMBER)
                                && !entity.setAttribute("minecraft:nothing", 1) && !entity.attribute("nothing"),
                        who + "a bad attribute was set or read");
            }
        }

        void persistentData(Server &server) {
            for (const Entity &entity: {server.player().entity(), server.spawn("pig", {6.5, 100, 6.5})}) {
                const std::string who = entity.type() + ": ";
                require(!entity.data("key") && entity.dataKeys().empty(), who + "data out of nowhere");
                require(entity.setData("key", "value") && entity.setData("another", ""), who + "the data was refused");
                require(entity.data("key") == "value" && entity.data("another") == "", who + "the data did not stay");
                require(entity.dataKeys() == std::vector<std::string>{"another", "key"}, who + "the keys");
                require(entity.removeData("another") && !entity.data("another"), who + "the key stayed");
                require(!entity.setData("", "value"), who + "an empty key was taken");
                LoadedPlugin other;
                other.mDescription.mName = "Other";
                require(PluginServerApi::get().entityData(PluginManager::toHandle(other), entity.handle(), "key")
                                == nullptr,
                        who + "another plugin reads the data");
            }
            const Entity pig = server.spawn("pig", {7.5, 100, 7.5});
            require(pig.setData("kept", "yes"), "the data was refused");
            pig.setNameTag("Saved");
            const std::vector<uint8_t> saved = pig.nbt();
            require(!saved.empty() && !server.player().entity().nbt().empty(), "nothing to save");
            const Entity copy = server.spawn("pig", {8.5, 100, 8.5});
            const uint64_t id = copy.runtimeId();
            require(copy.setNbt(saved), "the saved pig was refused");
            require(copy.data("kept") == "yes" && copy.nameTag() == "Saved" && copy.runtimeId() == id,
                    "the saved pig was not loaded");
            require(falcon::Server::entity(id)->handle() == copy.handle(), "the loaded pig is not tracked");
            require(!copy.setNbt({0xff, 0x01}) && !copy.setNbt({}) && !server.player().entity().setNbt(saved),
                    "bad data was loaded");
        }

        void tagsAndTargets(Server &server) {
            const Entity zombie = server.spawn("zombie", {6.5, 100, 6.5});
            const Entity body = server.player().entity();
            require(zombie.addTag("boss") && !zombie.addTag("boss") && !zombie.addTag(""),
                    "the tag was not added once");
            require(zombie.hasTag("boss") && zombie.tags() == std::vector<std::string>{"boss"}, "the tag is missing");
            require(zombie.removeTag("boss") && !zombie.removeTag("boss") && zombie.tags().empty(), "the tag stayed");

            require(!zombie.attackTarget() && zombie.setAttackTarget(body), "the zombie took no target");
            require(zombie.attackTarget() && zombie.attackTarget()->handle() == body.handle(), "the target is another");
            require(!zombie.setAttackTarget(zombie) && !body.setAttackTarget(zombie) && !body.attackTarget(),
                    "a target nobody can have was taken");
            require(zombie.clearAttackTarget() && !zombie.attackTarget(), "the target stayed");
        }

        void equipment(Server &server) {
            using falcon::EquipmentSlot;
            const Entity zombie = server.spawn("zombie", {6.5, 100, 6.5});
            const falcon::Item sword = *falcon::Item::create("iron_sword");
            for (const EquipmentSlot slot:
                 {EquipmentSlot::Mainhand, EquipmentSlot::Offhand, EquipmentSlot::Head, EquipmentSlot::Chest,
                  EquipmentSlot::Legs, EquipmentSlot::Feet, EquipmentSlot::Body}) {
                const std::string where = "slot " + std::to_string((int) slot);
                require(zombie.setEquipment(slot, sword), where + " was refused");
                const auto held = zombie.equipment(slot);
                require(held && held->identifier() == "minecraft:iron_sword", where + " is empty");
                require(zombie.clearEquipment(slot), where + " was not cleared");
                require(!zombie.equipment(slot) || zombie.equipment(slot)->isEmpty(), where + " still holds it");
            }
            require(!zombie.setEquipment((EquipmentSlot) 7, sword)
                            && !server.player().entity().setEquipment(EquipmentSlot::Head, sword),
                    "a slot that does not exist took an item");
        }

        void riding(Server &server) {
            const Entity boat = server.spawn("boat", {6.5, 100, 6.5});
            const Entity pig = server.spawn("pig", {7.5, 100, 7.5});
            const Entity body = server.player().entity();
            require(!body.vehicle() && boat.passengers().empty(), "somebody rides already");
            require(body.mount(boat), "the player did not get in");
            require(pig.mount(boat), "the pig did not get in");
            require(body.vehicle() && body.vehicle()->handle() == boat.handle(), "the player rides something else");
            const auto riders = boat.passengers();
            require(riders.size() == 2 && riders[0].handle() == body.handle() && riders[1].handle() == pig.handle(),
                    "the boat does not list its riders");
            require(!boat.mount(boat) && !boat.mount(body), "an impossible ride was made");
            body.dismount();
            require(!body.vehicle() && boat.passengers().size() == 1, "the player still rides");
            boat.ejectPassengers();
            require(!pig.vehicle() && boat.passengers().empty(), "the pig still rides");
        }

        void components(Server &server) {
            const Entity golem = server.spawn("iron_golem", {6.5, 100, 6.5});
            const float width = golem.width();
            require(golem.hasComponent("minecraft:behavior.random_stroll") && !golem.hasComponent("minecraft:rideable"),
                    "the components are not the definition's");
            require(golem.setComponent("minecraft:scale", R"({"value":2.0})")
                            && golem.setComponent("minecraft:rideable"),
                    "the components were refused");
            near(golem.width(), width * 2, "the scaled width");
            require(golem.hideComponent("minecraft:behavior.random_stroll")
                            && !golem.hasComponent("minecraft:behavior.random_stroll"),
                    "the stroll was not hidden");
            require(golem.ownComponents().size() == 3
                            && golem.ownComponent("minecraft:behavior.random_stroll") == "null"
                            && golem.ownComponent("minecraft:scale") && !golem.ownComponent("minecraft:health"),
                    "the own components are not listed");
            require(golem.removeComponent("minecraft:scale") && !golem.removeComponent("minecraft:scale"),
                    "the scale was not taken back once");
            near(golem.width(), width, "the width again");
            require(!golem.setComponent("scale", "{}") && !golem.setComponent("minecraft:scale", "[]")
                            && !golem.setComponent("minecraft:scale", "{"),
                    "a bad component was taken");
            const Entity body = server.player().entity();
            require(body.setComponent("minecraft:scale", R"({"value":0.5})") && body.hasComponent("minecraft:scale")
                            && body.ownComponents() == std::vector<std::string>{"minecraft:scale"},
                    "a player took no component");
        }

        void properties(Server &server) {
            const Entity bee = server.spawn("bee", {6.5, 103, 6.5});
            same(bee.property("minecraft:has_nectar").value_or("none"), std::string("false"), "the nectar");
            require(bee.setProperty("minecraft:has_nectar", "true") && bee.property("minecraft:has_nectar") == "true",
                    "the nectar did not change");
            require(!bee.setProperty("minecraft:has_nectar", "maybe") && !bee.setProperty("minecraft:nothing", "1")
                            && !bee.property("minecraft:nothing"),
                    "a bad property was set or read");
            require(bee.resetProperty("minecraft:has_nectar") && bee.property("minecraft:has_nectar") == "false"
                            && !bee.resetProperty("minecraft:nothing"),
                    "the nectar was not reset");
            require(!server.player().entity().setProperty("minecraft:has_nectar", "true"), "a player is a bee");
        }

        void definitionEvents(Server &server) {
            const Entity wolf = server.spawn("wolf", {6.5, 100, 6.5});
            require(!wolf.hasComponent("minecraft:angry"), "the wolf starts angry");
            require(wolf.triggerEvent("minecraft:become_angry"), "the event was refused");
            require(wolf.hasComponent("minecraft:angry"), "the event changed nothing");
            require(!wolf.triggerEvent("") && !server.player().entity().triggerEvent("minecraft:become_angry"),
                    "an event nobody has ran");
            require(!wolf.triggerEvent("minecraft:no_such_event"), "an event the wolf does not have ran");
        }

        void commands(Server &server) {
            const Entity pig = server.spawn("pig", {6.5, 100, 6.5});
            same(pig.executeCommand("setblock ~ ~3 ~ gold_block"), 1, "the targets of the command");
            same(server.blockAt(Vector3i(6, 103, 6)), std::string("minecraft:gold_block"), "the block over the pig");
            same(pig.executeCommand("nosuchcommand"), -1, "an unknown command");
            same(pig.executeCommand(""), -1, "an empty command");
            same(pig.executeCommand("kill @e[type=cow]"), 0, "a command without targets");
            same(pig.executeCommand("/kill @s"), 1, "the pig itself");
            require(!pig.isAlive(), "the pig is not who ran the command");
        }

        void droppedItems(Server &server) {
            const falcon::Item stack = *falcon::Item::create("diamond", 3);
            const auto dropped = server.world().spawnItem({6.5, 101, 6.5}, stack, {0, 0.25, 0}, 33);
            require(dropped.has_value(), "nothing was dropped");
            same(dropped->type(), std::string("minecraft:item"), "the type of a dropped item");
            require(dropped->droppedItem() && dropped->droppedItem()->identifier() == "minecraft:diamond"
                            && dropped->droppedItem()->count() == 3,
                    "another stack was dropped");
            require(dropped->motion() == Vec3(0, 0.25, 0), "the drop was pushed elsewhere");
            same(dropped->pickupDelay(), 33, "the delay");
            dropped->setPickupDelay(5);
            same(dropped->pickupDelay(), 5, "the new delay");
            const auto other = server.world().spawnItem({7.5, 101, 6.5}, stack);
            require(other && other->pickupDelay() == 10, "the default delay");
            require(falcon::Server::entity(dropped->runtimeId())->handle() == dropped->handle(),
                    "the item is not found");
            require(!server.player().entity().droppedItem(), "a player is a dropped item");
            server.world().dropItem({8.5, 101, 8.5}, stack);
            const auto items = server.mOwner.getItemEntities().size();
            same(items, (size_t) 3, "the dropped items");
            dropped->remove();
            require(!falcon::Server::entity(dropped->runtimeId()), "the removed item is found");
        }
    }

    std::vector<Case> entityCases() {
        return {{"identity", &identity},
                {"movement", &movement},
                {"health", &health},
                {"damage-causes", &damageCauses},
                {"appearance", &appearance},
                {"states", &states},
                {"effects", &effects},
                {"attributes", &attributes},
                {"data", &persistentData},
                {"tags-and-targets", &tagsAndTargets},
                {"equipment", &equipment},
                {"riding", &riding},
                {"components", &components},
                {"properties", &properties},
                {"triggers", &definitionEvents},
                {"commands", &commands},
                {"dropped-items", &droppedItems}};
    }
}
