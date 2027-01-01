#include "PluginApiTestSupport.h"

#include "Network/Handler/MovementHandler.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Item/EnchantmentData.h"
#include "World/Level/Block/VanillaBlocks.h"

#include <algorithm>

namespace PluginApiTests {
    namespace {
        using falcon::BlockPos;
        using falcon::Entity;
        using falcon::Item;
        using falcon::Vec3;

        void spawnsAndRemovals(Server &server) {
            bool refuse = true;
            Watch<falcon::EntitySpawnEvent> spawn([&](falcon::EntitySpawnEvent &event) {
                require(event.entity().type() == "minecraft:pig" && event.level().handle() == server.world().handle()
                                && event.position() == Vec3(6.5, 100, 6.5),
                        "what spawns");
                event.setCancelled(refuse);
            });
            require(!server.world().spawnEntity("pig", {6.5, 100, 6.5}), "a refused pig spawned");
            refuse = false;
            const Entity pig = server.spawn("pig", {6.5, 100, 6.5});
            spawn.expect(2, "the spawns");
            const uint64_t id = pig.runtimeId();
            Watch<falcon::EntityRemoveEvent> gone([&](falcon::EntityRemoveEvent &event) {
                require(event.entity().runtimeId() == id && event.level().handle() == server.world().handle()
                                && event.position() == Vec3(6.5, 100, 6.5),
                        "what goes");
            });
            pig.remove();
            gone.expect(0, "a removal before its time");
            server.flush();
            gone.expect(1, "the removal");
        }

        void damage(Server &server) {
            const Entity pig = server.spawn("pig", {4.5, 100, 2.5});
            bool refuse = true;
            Watch<falcon::EntityDamageEvent> hit([&](falcon::EntityDamageEvent &event) {
                require(event.entity().handle() == pig.handle() && event.attacker()
                                && event.attacker()->handle() == server.player().entity().handle()
                                && !event.cause().empty(),
                        "who is hit");
                near(event.amount(), 1, "the damage of a fist");
                require(event.knockback() && event.immunityTicks() == 10, "the push");
                (void) event.directSource();
                event.setAmount(3);
                event.setKnockback(0, 0);
                event.setImmunityTicks(25);
                event.setCancelled(refuse);
            });
            Watch<falcon::PlayerItemAttackEntityEvent> attack([&](falcon::PlayerItemAttackEntityEvent &event) {
                require(event.player().name() == "Tester" && event.target().handle() == pig.handle()
                                && event.item().isEmpty(),
                        "the attack");
            });
            Watch<falcon::PlayerHitEntityEvent> landed([&](falcon::PlayerHitEntityEvent &event) {
                require(event.player().name() == "Tester" && event.target().handle() == pig.handle(), "the hit");
            });
            server.mPlayer.setRotation(Vector3f(40, -90, 0));
            server.clickEntity(server.mPlayer, pig, true);
            hit.expect(1, "the refused hit");
            near(pig.health(), 10, "the health after a refused hit");
            refuse = false;
            server.mPlayer.tickCombat(20);
            server.clickEntity(server.mPlayer, pig, true);
            hit.expect(1, "the hit");
            attack.expect(2, "the attacks");
            landed.atLeastOnce("the hits that landed");
            near(pig.health(), 7, "the health after the plugin's damage");
            same(pig.immunityTicks(), 25, "the plugin's immunity");
            near(pig.motion().x, 0, "the plugin's push");

            Watch<falcon::PlayerItemAttackEntityEvent> veto(
                    [&](falcon::PlayerItemAttackEntityEvent &event) { event.cancel(); });
            pig.setImmunityTicks(0);
            server.mPlayer.tickCombat(20);
            server.clickEntity(server.mPlayer, pig, true);
            veto.expect(1, "the refused attack");
            hit.expect(0, "the damage of a refused attack");

            Watch<falcon::PlayerInteractEntityEvent> interact([&](falcon::PlayerInteractEntityEvent &event) {
                require(event.player().name() == "Tester" && event.entity().handle() == pig.handle(), "the click");
                event.cancel();
            });
            server.clickEntity(server.mPlayer, pig, false);
            interact.expect(1, "the click");
        }

        void deathAndHealing(Server &server) {
            const Entity cow = server.spawn("cow", {4.5, 100, 2.5});
            bool refuse = true;
            Watch<falcon::EntityHealEvent> heal([&](falcon::EntityHealEvent &event) {
                require(event.entity().handle() == cow.handle() && event.amount() == 4
                                && event.cause() == "regeneration",
                        "the heal");
                event.setAmount(1);
                event.setCancelled(refuse);
            });
            cow.setHealth(5);
            Server::actorOf(cow).heal(4, HealCause::Regeneration);
            near(cow.health(), 5, "the health after a refused heal");
            refuse = false;
            Server::actorOf(cow).heal(4, HealCause::Regeneration);
            near(cow.health(), 6, "the health after the plugin's heal");
            heal.expect(2, "the heals");

            Watch<falcon::EntityDeathEvent> death([&](falcon::EntityDeathEvent &event) {
                require(event.entity().handle() == cow.handle() && event.attacker()
                                && event.attacker()->handle() == server.player().entity().handle(),
                        "who died");
                const auto drops = event.drops();
                require(std::any_of(drops.begin(), drops.end(),
                                    [](const Item &item) { return item.identifier() == "minecraft:beef"; })
                                && event.experience() > 0,
                        "what a cow drops");
                event.setDrops({*Item::create("emerald", 2)});
                event.setExperience(0);
            });
            require(cow.damage(50, "", server.player().entity()), "the cow took no damage");
            death.expect(1, "the death");
            require(server.mOwner.getItemEntities().size() == 1
                            && server.mOwner.getItemEntities()[0]->getItem().mDefinition->getIdentifier()
                                       == "minecraft:emerald",
                    "the drops are not the plugin's");
            for (const Entity &entity: server.world().entities())
                require(entity.type() != "minecraft:xp_orb", "experience dropped anyway");
        }

        void effects(Server &server) {
            using falcon::EffectType;
            bool refuse = true;
            Watch<falcon::EntityEffectAddEvent> add([&](falcon::EntityEffectAddEvent &event) {
                require(event.entity().handle() == server.player().entity().handle()
                                && event.effect().type == EffectType::Haste && event.effect().duration == 100
                                && event.effect().amplifier == 2,
                        "the effect");
                event.setCancelled(refuse);
            });
            Watch<falcon::EntityEffectAddAfterEvent> added([&](falcon::EntityEffectAddAfterEvent &event) {
                require(event.player().name() == "Tester" && event.effect().type == EffectType::Haste
                                && event.effect().duration == 100,
                        "the effect added");
            });
            require(!server.player().entity().addEffect(EffectType::Haste, 100, 2), "a refused effect was added");
            added.expect(0, "an effect nobody has");
            refuse = false;
            require(server.player().entity().addEffect(EffectType::Haste, 100, 2), "the effect was refused");
            add.expect(2, "the effects");
            added.expect(1, "the effect added");
        }

        void targetsAndTaming(Server &server) {
            const Entity zombie = server.spawn("zombie", {6.5, 100, 6.5});
            const Entity body = server.player().entity();
            bool refuse = true;
            Watch<falcon::EntityTargetEvent> target([&](falcon::EntityTargetEvent &event) {
                require(event.entity().handle() == zombie.handle() && event.target()
                                && event.target()->handle() == body.handle(),
                        "the target");
                event.setCancelled(refuse);
            });
            require(!zombie.setAttackTarget(body) && !zombie.attackTarget(), "a refused target was taken");
            refuse = false;
            require(zombie.setAttackTarget(body), "the target was refused");
            target.expect(2, "the targets");

            const Entity wolf = server.spawn("wolf", {4.5, 100, 2.5});
            server.tick();
            auto &mob = dynamic_cast<MobActor &>(Server::actorOf(wolf));
            refuse = true;
            Watch<falcon::EntityTameEvent> tame([&](falcon::EntityTameEvent &event) {
                require(event.entity().handle() == wolf.handle() && event.tamer()
                                && event.tamer()->handle() == body.handle(),
                        "who is tamed");
                event.setCancelled(refuse);
            });
            require(!mob.tameTo(server.mOwner, server.mPlayer, "minecraft:tameable", false) && !mob.isTamed(),
                    "a refused taming");
            refuse = false;
            require(mob.tameTo(server.mOwner, server.mPlayer, "minecraft:tameable", false) && mob.isTamed(),
                    "the taming");
            tame.expect(2, "the tamings");
        }

        void riding(Server &server) {
            const Entity boat = server.spawn("boat", {4.5, 100, 2.5});
            const Entity pig = server.spawn("pig", {5.5, 100, 2.5});
            bool refuse = true;
            Watch<falcon::EntityMountEvent> mount([&](falcon::EntityMountEvent &event) {
                require(event.entity().handle() == pig.handle() && event.vehicle()
                                && event.vehicle()->handle() == boat.handle(),
                        "who rides");
                event.setCancelled(refuse);
            });
            Watch<falcon::EntityDismountEvent> dismount([&](falcon::EntityDismountEvent &event) {
                require(event.entity().handle() == pig.handle() && event.vehicle()
                                && event.vehicle()->handle() == boat.handle(),
                        "who gets off");
            });
            require(!pig.mount(boat) && !pig.vehicle(), "a refused ride was made");
            refuse = false;
            require(pig.mount(boat), "the ride was refused");
            mount.expect(2, "the rides");
            pig.dismount();
            dismount.expect(1, "the end of the ride");
        }

        void breeding(Server &server) {
            bool refuse = true;
            Watch<falcon::EntityBreedEvent> breed([&](falcon::EntityBreedEvent &event) {
                require(event.partner() && event.babyType() == "minecraft:cow"
                                && event.entity().handle() != event.partner()->handle(),
                        "the parents");
                event.setCancelled(refuse);
            });
            const auto court = [&](double z) {
                server.hold("wheat", 2);
                for (const double x: {4.5, 5.5}) {
                    // grown or young: its first tick says
                    Entity cow = server.spawn("cow", {x, 100, z});
                    server.tick();
                    while (cow.hasComponent("minecraft:is_baby")) {
                        cow.remove();
                        server.flush();
                        cow = server.spawn("cow", {x, 100, z});
                        server.tick();
                    }
                    server.clickEntity(server.mPlayer, cow, false);
                }
                for (int tick = 0; tick < 400 && breed.calls() == 0; ++tick)
                    server.tick();
            };
            const auto cows = [&] {
                falcon::EntityQuery query;
                query.type = "cow";
                return server.world().queryEntities(query).size();
            };
            court(2.5);
            breed.expect(1, "the refused calf");
            same(cows(), (size_t) 2, "the cows after a refusal");
            refuse = false;
            court(4.5);
            breed.expect(1, "the calf");
            require(cows() > 4, "no calf was born");
        }

        void transformation(Server &server) {
            const Entity mooshroom = server.spawn("mooshroom", {6.5, 100, 6.5});
            const uint64_t id = mooshroom.runtimeId();
            Watch<falcon::EntityTransformEvent> transform([&](falcon::EntityTransformEvent &event) {
                require(event.entity().runtimeId() == id && event.result().type() == "minecraft:cow",
                        "what it became: " + event.result().type());
            });
            require(mooshroom.triggerEvent("become_cow"), "the event was refused");
            server.tick(5);
            transform.expect(1, "the transformation");
        }

        void teleport(Server &server) {
            const Entity pig = server.spawn("pig", {6.5, 100, 6.5});
            const falcon::Level nether = *falcon::Server::level(falcon::Dimension::Nether);
            require(nether.loadChunk(0, 0), "the nether is not loaded");
            bool refuse = true;
            bool elsewhere = false;
            Watch<falcon::EntityTeleportEvent> event([&](falcon::EntityTeleportEvent &event) {
                require(event.entity().handle() == pig.handle() && event.from() == Vec3(6.5, 100, 6.5)
                                && event.to() == Vec3(8.5, 100, 8.5) && event.cause() == "plugin" && event.level()
                                && event.level()->handle() == server.world().handle(),
                        "the teleport");
                event.setCancelled(refuse);
                event.setTo({9.5, 90, 9.5});
                if (elsewhere)
                    require(event.setLevel(nether), "the level was refused");
            });
            pig.teleport({8.5, 100, 8.5});
            require(pig.position() == Vec3(6.5, 100, 6.5), "a refused teleport was made");
            refuse = false;
            elsewhere = true;
            pig.teleport({8.5, 100, 8.5});
            event.expect(2, "the teleports");
            require(pig.position() == Vec3(9.5, 90, 9.5) && pig.level().handle() == nether.handle(),
                    "the pig went elsewhere");
        }

        void fallingBlocks(Server &server) {
            bool refuse = true;
            bool gold = false;
            Watch<falcon::EntityBlockChangeEvent> land([&](falcon::EntityBlockChangeEvent &event) {
                require(event.entity().type() == "minecraft:falling_block"
                                && event.level().handle() == server.world().handle()
                                && event.position() == BlockPos(6, 100, 6) && event.blockName() == "minecraft:sand"
                                && event.newBlock().find("minecraft:sand") != std::string::npos,
                        "what lands");
                event.setCancelled(refuse);
                if (gold)
                    event.setNewBlock(R"({"identifier":"minecraft:gold_block","states":{}})");
            });
            const auto drop = [&] {
                server.setBlock(Vector3i(6, 103, 6), "sand");
                for (int tick = 0; tick < 60 && land.calls() == 0; ++tick)
                    server.tick();
                server.tick(2);
            };
            drop();
            land.expect(1, "the refused sand");
            same(server.blockAt(Vector3i(6, 100, 6)), std::string("minecraft:air"), "the ground after a refusal");
            refuse = false;
            gold = true;
            drop();
            land.expect(1, "the sand");
            same(server.blockAt(Vector3i(6, 100, 6)), std::string("minecraft:gold_block"), "the plugin's block");
        }

        void farmland(Server &server) {
            server.mLevel.setBlockState(4, 99, 2, BlockState("minecraft:farmland"));
            bool refuse = true;
            Watch<falcon::EntityTrampleFarmlandEvent> trample([&](falcon::EntityTrampleFarmlandEvent &event) {
                require(event.entity().handle() == server.player().entity().handle()
                                && event.level().handle() == server.world().handle()
                                && event.position() == BlockPos(4, 99, 2),
                        "who tramples");
                event.setCancelled(refuse);
            });
            const auto jump = [&] {
                const BlockState state = server.mLevel.getBlockState(4, 99, 2);
                VanillaBlocks::fromState(state)->onFallOn(server.mOwner, server.mPlayer, Vector3i(4, 99, 2), state, 10);
            };
            jump();
            same(server.blockAt(Vector3i(4, 99, 2)), std::string("minecraft:farmland"), "the farmland after a refusal");
            refuse = false;
            jump();
            trample.expect(2, "the trampling");
            same(server.blockAt(Vector3i(4, 99, 2)), std::string("minecraft:dirt"), "the trampled farmland");
        }

        void clouds(Server &server) {
            ServerNetworkHandler::AreaEffectCloudSettings settings;
            settings.mRadius = 3;
            settings.mDuration = 200;
            // swiftness
            settings.mPotionId = 14;
            bool refuse = true;
            Watch<falcon::AreaEffectCloudApplyEvent> apply([&](falcon::AreaEffectCloudApplyEvent &event) {
                require(event.cloud().type() == "minecraft:area_effect_cloud"
                                && event.level().handle() == server.world().handle()
                                && event.details().find("\"entities\":[7001]") != std::string::npos
                                && event.details().find("\"effects\":[[1,") != std::string::npos,
                        "the cloud: " + event.details());
                event.setDetails(R"({"effects":[[3,80,0,true,false]]})");
                event.setCancelled(refuse);
            });
            const auto breathe = [&] {
                ServerActor *cloud = server.mOwner.spawnAreaEffectCloud(server.mLevel, server.mPlayer.getPosition(),
                                                                        settings);
                require(cloud != nullptr, "no cloud");
                const int64_t id = cloud->getUniqueId();
                for (int tick = 0; tick < 60 && apply.calls() == 0; ++tick)
                    server.tick();
                server.mOwner.removeActor(id);
            };
            breathe();
            apply.expect(1, "the refused cloud");
            require(server.player().entity().effects().empty(), "a refused cloud gave an effect");
            refuse = false;
            breathe();
            apply.expect(1, "the cloud");
            require(server.player().entity().hasEffect(falcon::EffectType::Haste)
                            && !server.player().entity().hasEffect(falcon::EffectType::Speed),
                    "the effects are not the plugin's");
        }

        void fire(Server &server) {
            bool refuse = true;
            Watch<falcon::EntityCombustByBlockEvent> block([&](falcon::EntityCombustByBlockEvent &event) {
                require(event.level().handle() == server.world().handle() && event.position() == BlockPos(2, 100, 2)
                                && event.entity().handle() == server.player().entity().handle() && event.seconds() > 0,
                        "what burns");
                event.setSeconds(3);
                event.setCancelled(refuse);
            });
            server.mLevel.setBlockState(2, 100, 2, BlockState("minecraft:lava"));
            const auto burn = [&] { MovementHandler::tickFluidEffects(server.mOwner, server.mPlayer); };
            burn();
            block.atLeastOnce("the refused fire");
            require(!server.player().entity().isOnFire(), "a refused fire burns");
            refuse = false;
            burn();
            block.atLeastOnce("the fire");
            same(server.mPlayer.getFireTicks(), 60, "the plugin's seconds");

            const Entity pig = server.spawn("pig", {4.5, 100, 6.5});
            refuse = true;
            Watch<falcon::EntityCombustByEntityEvent> entity([&](falcon::EntityCombustByEntityEvent &event) {
                require(event.entity().handle() == pig.handle() && event.source()
                                && event.source()->handle() == server.player().entity().handle()
                                && event.seconds() == 8,
                        "who burns");
                event.setSeconds(2);
                event.setCancelled(refuse);
            });
            Item sword = *Item::create("iron_sword");
            sword.setEnchantmentLevel(EnchantmentIds::FIRE_ASPECT, 2);
            const ItemStack &weapon = *reinterpret_cast<const ItemStack *>(sword.handle());
            Server::actorOf(pig).onMeleeEnchantmentHit(weapon, server.mOwner, server.mPlayer);
            require(!pig.isOnFire(), "a refused sword burns");
            refuse = false;
            Server::actorOf(pig).onMeleeEnchantmentHit(weapon, server.mOwner, server.mPlayer);
            entity.expect(2, "the burning swords");
            same(Server::actorOf(pig).getFireTicks(), 40, "the plugin's seconds of a sword");
        }

        void explosion(Server &server) {
            server.setBlock(Vector3i(8, 100, 8), "dirt");
            server.setBlock(Vector3i(6, 100, 8), "dirt");
            const Entity tnt = server.spawn("tnt", {7.5, 100, 8.5});
            enum class Answer { Refuse, Harmless, Blocks };
            Answer answer = Answer::Refuse;
            Watch<falcon::EntityPreExplodeEvent> before([&](falcon::EntityPreExplodeEvent &event) {
                require(event.entity().type() == "minecraft:tnt" && event.level().handle() == server.world().handle()
                                && event.radius() == 4 && event.breaksBlocks() && event.fireChance() == 0,
                        "what explodes");
                near(event.position().x, 7.5, "where it explodes");
                event.setCancelled(answer == Answer::Refuse);
                event.setRadius(3);
                if (answer == Answer::Harmless) {
                    event.setOptions(R"({"breakBlocks":false,"fireChance":0.25})");
                    require(!event.breaksBlocks() && event.fireChance() == 0.25, "the options were not read back");
                }
            });
            Watch<falcon::ExplosionEvent> blast([&](falcon::ExplosionEvent &event) {
                require(event.source() && event.source()->type() == "minecraft:tnt"
                                && event.level().handle() == server.world().handle() && event.power() == 3,
                        "the blast");
                near(event.position().z, 8.5, "where the blast is");
                if (answer == Answer::Blocks) {
                    const auto blocks = event.blocks();
                    require(std::find(blocks.begin(), blocks.end(), BlockPos(8, 100, 8)) != blocks.end(),
                            "the blocks blown up");
                    event.setBlocks({BlockPos(6, 100, 8)});
                    event.setPower(2);
                }
            });
            const auto explode = [&] {
                const auto &source = static_cast<const ServerActor &>(Server::actorOf(tnt));
                server.mOwner.explodeAfterActors(server.mLevel, Vector3f(7.5f, 100.5f, 8.5f), 4, source, true);
            };
            explode();
            blast.expect(0, "a refused blast");
            answer = Answer::Harmless;
            explode();
            blast.expect(1, "the harmless blast");
            same(server.blockAt(Vector3i(8, 100, 8)), std::string("minecraft:dirt"), "the dirt of a harmless blast");
            answer = Answer::Blocks;
            explode();
            before.expect(3, "the explosions");
            blast.expect(1, "the blast");
            require(server.blockAt(Vector3i(8, 100, 8)) == "minecraft:dirt"
                            && server.blockAt(Vector3i(6, 100, 8)) == "minecraft:air",
                    "the blast did not take the plugin's blocks");

            Watch<falcon::ExplosionEvent> veto([&](falcon::ExplosionEvent &event) { event.cancel(); });
            server.setBlock(Vector3i(6, 100, 8), "dirt");
            explode();
            same(server.blockAt(Vector3i(6, 100, 8)), std::string("minecraft:dirt"), "the dirt of a refused blast");
        }

        void shooting(Server &server) {
            server.hold("bow");
            server.player().inventory().setItem(9, *Item::create("arrow", 10));
            server.mPlayer.setRotation(Vector3f(0, 0, 0));
            enum class Answer { Refuse, Slow, Replace };
            Answer answer = Answer::Refuse;
            const Entity pig = server.spawn("pig", {12.5, 100, 12.5});
            Watch<falcon::EntityShootBowEvent> shoot([&](falcon::EntityShootBowEvent &event) {
                require(event.player().name() == "Tester"
                                && event.entity().handle() == server.player().entity().handle() && event.projectile()
                                && event.projectile()->type() == "minecraft:arrow"
                                && event.bow().identifier() == "minecraft:bow" && event.force() > 0,
                        "the shot");
                event.setCancelled(answer == Answer::Refuse);
                event.setForce(0.5);
                if (answer == Answer::Replace)
                    event.setReplacement(std::to_string(pig.runtimeId()));
            });
            bool refuseLaunch = false;
            uint64_t launched = 0;
            Watch<falcon::ProjectileLaunchEvent> launch([&](falcon::ProjectileLaunchEvent &event) {
                require(event.shooter() && event.shooter()->handle() == server.player().entity().handle(),
                        "the shooter");
                launched = event.projectile().runtimeId();
                event.setCancelled(refuseLaunch);
            });
            const auto shot = [&] {
                const ItemStack bow = server.mPlayer.getInventory().getItemInHand();
                return server.mOwner.spawnProjectile(server.mPlayer, "minecraft:arrow", 1, 0, &bow);
            };
            require(shot() == nullptr, "a refused shot was made");
            launch.expect(0, "the launch of a refused shot");
            answer = Answer::Slow;
            ServerActor *arrow = shot();
            require(arrow != nullptr && arrow->getRuntimeId() == launched, "the arrow was not shot");
            const Vector3f &motion = arrow->getMotion();
            const float speed = std::sqrt(motion.x * motion.x + motion.y * motion.y + motion.z * motion.z);
            // a shot strays a little
            require(speed > 0.45f && speed < 0.55f, "the plugin's force: " + std::to_string(speed));
            answer = Answer::Replace;
            ServerActor *replaced = shot();
            require(replaced != nullptr && replaced->getRuntimeId() == pig.runtimeId() && launched == pig.runtimeId(),
                    "the pig was not shot in its place");
            shoot.expect(3, "the shots");
            launch.expect(2, "the launches");
            refuseLaunch = true;
            answer = Answer::Slow;
            require(shot() == nullptr, "a refused launch was made");
        }

        void impacts(Server &server) {
            const Entity pig = server.spawn("pig", {2.5, 100, 6.5});
            bool refuse = false;
            bool block = false;
            Watch<falcon::ProjectileHitEvent> hit([&](falcon::ProjectileHitEvent &event) {
                require(event.projectile().type() == "minecraft:snowball" && event.shooter()
                                && event.shooter()->handle() == server.player().entity().handle()
                                && event.level().handle() == server.world().handle(),
                        "what hits");
                if (block) {
                    require(event.hitBlock() && !event.target() && event.blockPosition() == BlockPos(2, 99, 8)
                                    && event.blockName() == "minecraft:stone",
                            "the block hit");
                    near(event.position().y, 100, "where the block was hit");
                } else {
                    require(!event.hitBlock() && event.target() && event.target()->handle() == pig.handle(),
                            "who was hit");
                }
                event.setCancelled(refuse);
            });
            const auto throwAt = [&](const Vector3f &from, const Vector3f &motion) {
                ServerActor *ball = server.mOwner.spawnActor(server.mLevel, "minecraft:snowball", from,
                                                             [&](ServerActor &actor) { actor.setMotion(motion); });
                require(ball != nullptr, "no snowball");
                ball->setProjectile(true);
                ball->setOwnerUniqueId(server.mPlayer.getUniqueId());
                for (int tick = 0; tick < 10 && hit.calls() == 0; ++tick)
                    server.tick();
            };
            // close: a pig does not wait
            const Vector3f &at = Server::actorOf(pig).getPosition();
            throwAt(Vector3f(at.x, at.y + 0.4f, at.z - 1.0f), Vector3f(0, 0, 1));
            hit.atLeastOnce("the snowball at the pig");
            block = true;
            throwAt(Vector3f(2.5f, 101.5f, 8.5f), Vector3f(0, -1, 0));
            hit.atLeastOnce("the snowball at the floor");
        }
    }

    std::vector<Case> entityEventCases() {
        return {{"spawns-and-removals", &spawnsAndRemovals},
                {"damage", &damage},
                {"death-and-healing", &deathAndHealing},
                {"effects", &effects},
                {"targets-and-taming", &targetsAndTaming},
                {"riding", &riding},
                {"breeding", &breeding},
                {"transformation", &transformation},
                {"teleport", &teleport},
                {"falling-blocks", &fallingBlocks},
                {"farmland", &farmland},
                {"clouds", &clouds},
                {"fire", &fire},
                {"explosion", &explosion},
                {"shooting", &shooting},
                {"impacts", &impacts}};
    }
}
