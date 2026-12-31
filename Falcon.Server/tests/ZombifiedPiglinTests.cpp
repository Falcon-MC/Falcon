#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/AI/Navigation/PathFinder.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    const int32_t TICKS_PER_SECOND = 20;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Arena {
        ServerNetworkHandler mOwner{"Zombified piglins", "", 1};
        Level &mLevel;

        explicit Arena(DimensionType dimension) : mLevel(mOwner.getWorlds().getDefault().getLevel(dimension)) {
            for (int32_t x = -2; x <= 2; x++) {
                for (int32_t z = -2; z <= 2; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            for (int32_t x = -12; x <= 26; x++) {
                for (int32_t z = -8; z <= 8; z++)
                    mLevel.setBlockState(x, 63, z, BlockState("minecraft:stone"));
            }
        }

        ServerPlayer &player(uint64_t runtimeId, const Vector3f &position) {
            const NetworkIdentifier id(std::to_string(runtimeId), runtimeId);
            ServerPlayer &player = mOwner.getPlayers().try_emplace(id, id, runtimeId).first->second;
            player.getAttributes() = ActorAttributes::createPlayerDefaults();
            player.moveToLevel(mLevel);
            player.setPosition(position);
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.getInventoryManager().attach(&player, &mOwner);
            return player;
        }

        MobActor &spawn(const char *identifier, const Vector3f &position, const char *event) {
            MobActor *mob = dynamic_cast<MobActor *>(mOwner.spawnActor(mLevel, identifier, position,
                    [event](ServerActor &actor) { static_cast<MobActor &>(actor).setSpawnEvent(event); }));
            require(mob != nullptr, identifier);
            mob->startDefinition(mOwner);
            return *mob;
        }

        void ticks(int32_t count) {
            // the world tick moves with the overworld, as a server tick does
            for (int32_t tick = 0; tick < count; tick++) {
                mOwner.getWorlds().getDefault().getOverworld().tickTime();
                // the server tick stays put without a full tick: a reservation for another tick frees the path budget
                PathFinder::tryReserveSearch(-1);
                mOwner.tickActors();
            }
        }

        size_t countOf(const char *identifier) {
            size_t found = 0;
            for (auto &entry: mOwner.getActors()) {
                if (entry.second->getTypeId() == identifier && !entry.second->isDead())
                    ++found;
            }
            return found;
        }

        MobActor *first(const char *identifier) {
            for (auto &entry: mOwner.getActors()) {
                if (entry.second->getTypeId() == identifier && !entry.second->isDead())
                    return dynamic_cast<MobActor *>(entry.second.get());
            }
            return nullptr;
        }
    };

    MobActor &adult(Arena &arena, const Vector3f &position) {
        return arena.spawn("minecraft:zombie_pigman", position, "spawn_adult");
    }

    // a blow angers the group in the box grown by broadcast_range 20, but one already after something; each angered one
    // passes it on
    void groupAnger() {
        Arena arena(DimensionType::Nether);
        ServerPlayer &player = arena.player(1, Vector3f(0.5f, 64.0f, 0.5f));
        MobActor &hit = adult(arena, Vector3f(0.5f, 64.0f, 2.5f));
        MobActor &near = adult(arena, Vector3f(19.5f, 64.0f, 2.5f));
        MobActor &corner = adult(arena, Vector3f(19.5f, 64.0f, 21.5f));
        MobActor &far = adult(arena, Vector3f(0.5f, 64.0f, -21.5f));
        MobActor &busy = adult(arena, Vector3f(-6.5f, 64.0f, 2.5f));
        MobActor &pig = arena.spawn("minecraft:pig", Vector3f(-10.5f, 64.0f, 2.5f), "minecraft:entity_spawned");
        // calm without its on_target_acquired: the pig does not make it angry and start a broadcast of its own
        busy.removeComponentGroup("minecraft:pig_zombie_calm");
        require(busy.setTarget(arena.mOwner, pig.getRuntimeId()), "the busy zombified piglin took no target");
        arena.ticks(2);
        require(!busy.hasComponentGroup("minecraft:pig_zombie_angry"), "the busy zombified piglin got angry at the pig");

        arena.mOwner.damageActor(hit, 1.0f, &player);
        arena.ticks(3);
        require(hit.getTarget(arena.mOwner) == &player && hit.hasComponentGroup("minecraft:pig_zombie_angry"),
                "the hurt zombified piglin is not angry at the player");
        require(near.getTarget(arena.mOwner) == &player, "a zombified piglin 19 blocks off stayed calm");
        require(corner.getTarget(arena.mOwner) == &player, "the box corner 19 blocks off on both axes stayed calm");
        require(busy.getTarget(arena.mOwner) == &pig, "a zombified piglin chasing a pig left the pig");
        require(far.getTarget(arena.mOwner) == nullptr, "a zombified piglin 24 blocks off was angered");

        // the anger is a component group: it survives a reload
        const Tag data = near.saveNbt();
        MobActor *loaded = dynamic_cast<MobActor *>(
                arena.mOwner.spawnActor(arena.mLevel, "minecraft:zombie_pigman", Vector3f(30.5f, 64.0f, 30.5f)));
        require(loaded != nullptr, "no zombified piglin to load into");
        loaded->loadNbt(data);
        require(loaded->hasComponentGroup("minecraft:pig_zombie_angry"), "the anger was lost on reload");
    }

    // the first wolf to see a sheep hands it to the other, which does not go for the one beside it
    void wolvesShareTheirPrey() {
        for (int32_t round = 0; round < 10; ++round) {
            Arena arena(DimensionType::Overworld);
            // the wolves search two ticks apart, at another point of their interval each round
            for (int32_t skipped = 0; skipped < round; ++skipped)
                arena.mOwner.allocateActorUniqueId();
            MobActor &west = arena.spawn("minecraft:wolf", Vector3f(-2.5f, 64.0f, 0.5f), "minecraft:spawn_wild_adult");
            MobActor &westSheep = arena.spawn("minecraft:sheep", Vector3f(-8.5f, 64.0f, 0.5f), "spawn_adult");
            MobActor &east = arena.spawn("minecraft:wolf", Vector3f(16.5f, 64.0f, 0.5f), "minecraft:spawn_wild_adult");
            MobActor &eastSheep = arena.spawn("minecraft:sheep", Vector3f(22.5f, 64.0f, 0.5f), "spawn_adult");
            arena.ticks(14);
            const Actor *prey = west.getTarget(arena.mOwner);
            require(prey == &westSheep || prey == &eastSheep, "a wolf ignored a sheep six blocks off");
            require(east.getTarget(arena.mOwner) == prey, "a wolf left the sheep another one handed it");
        }
    }

    // a bolt on a pig: no damage, then a zombified piglin after the half second delay
    void pigStruckByLightning() {
        Arena arena(DimensionType::Overworld);
        // spawn_adult: entity_spawned makes one pig in twenty a baby
        MobActor &pig = arena.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 0.5f), "minecraft:spawn_adult");
        arena.mOwner.strikeLightning(arena.mLevel, pig.getPosition());
        require(pig.hasComponentGroup("minecraft:pig_transform"), "the bolt did not start the pig's transformation");
        arena.ticks(5);
        require(arena.countOf("minecraft:zombie_pigman") == 0, "the pig converted before its half second");
        arena.ticks(10);
        require(arena.countOf("minecraft:pig") == 0 && arena.countOf("minecraft:zombie_pigman") == 1,
                "the pig did not become a zombified piglin");
        MobActor *zombified = arena.first("minecraft:zombie_pigman");
        require(zombified->hasComponentGroup("minecraft:pig_zombie_adult"), "the adult pig gave a baby");
    }

    // entity_transformed reads is_baby on the pig: a baby pig gives a baby zombified piglin
    void babyPigStruckByLightning() {
        Arena arena(DimensionType::Overworld);
        MobActor &pig = arena.spawn("minecraft:pig", Vector3f(0.5f, 64.0f, 0.5f), "minecraft:entity_born");
        arena.mOwner.strikeLightning(arena.mLevel, pig.getPosition());
        arena.ticks(15);
        require(arena.countOf("minecraft:pig") == 0 && arena.countOf("minecraft:zombie_pigman") == 1,
                "the baby pig did not become a zombified piglin");
        MobActor *zombified = arena.first("minecraft:zombie_pigman");
        require(zombified->hasComponentGroup("minecraft:pig_zombie_baby")
                        && !zombified->hasComponentGroup("minecraft:pig_zombie_adult"),
                "the baby pig gave an adult");
    }

    // the 1.26.70 definitions list the transformation sound; an unarmed piglin stays unarmed
    void piglinZombifiesWithItsSound() {
        Arena arena(DimensionType::Overworld);
        ServerPlayer &listener = arena.player(1, Vector3f(4.5f, 64.0f, 0.5f));
        for (int32_t x = -2; x <= 2; x++) {
            for (int32_t z = -2; z <= 2; z++)
                listener.rememberSentChunk(((int64_t) x << 32) | (uint32_t) z);
        }
        std::vector<std::string> sounds;
        arena.mOwner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::LevelSoundEvent)
                return false;
            ReadOnlyBinaryStream body(bytes);
            LevelSoundEventPacket packet;
            packet.readHeader(body);
            packet.read(body, arena.mOwner.getCodecContext());
            sounds.push_back(packet.mSound);
            return false;
        });

        MobActor &piglin = arena.spawn("minecraft:piglin", Vector3f(0.5f, 64.0f, 0.5f), "minecraft:entity_spawned");
        for (int slot = 0; slot < MobEquipment::SLOT_COUNT; ++slot)
            piglin.getEquipment().setSlot(slot, ItemStack::air());
        piglin.fireEvent(arena.mOwner, "become_zombie_event");
        arena.ticks(2);
        arena.mOwner.getNetworkHandler().setOutboundFilter(nullptr);

        MobActor *zombified = arena.first("minecraft:zombie_pigman");
        require(zombified != nullptr && arena.countOf("minecraft:piglin") == 0, "the piglin did not zombify");
        require(std::count(sounds.begin(), sounds.end(), "converted_to_zombified") == 1,
                "the zombification played no sound");
        require(zombified->getEquipment().getSlot(MobEquipment::MAINHAND).isAir(),
                "the unarmed piglin became an armed zombified piglin");
    }

    // a portal's ticks let them out in the overworld only, one block in front of it and on the ground
    void portalsLetThemOut() {
        for (const DimensionType dimension: {DimensionType::Overworld, DimensionType::Nether}) {
            Arena arena(dimension);
            const Vector3i at(4, 65, 0);
            BlockState portal("minecraft:portal");
            portal.mStates = Tag::ofCompound();
            portal.mStates.putString("portal_axis", "x");
            arena.mLevel.setBlockState(at.x, 64, at.z, portal);
            arena.mLevel.setBlockState(at.x, at.y, at.z, portal);
            const Block *block = VanillaBlocks::fromIdentifier("minecraft:portal");
            for (int tick = 0; tick < 20000; ++tick)
                block->onRandomTick(arena.mOwner, arena.mLevel, at, portal);
            const size_t found = arena.countOf("minecraft:zombie_pigman");
            if (dimension == DimensionType::Nether) {
                require(found == 0, "a portal of the Nether let a zombified piglin out");
                continue;
            }
            require(found > 0, "20000 ticks of a portal let no zombified piglin out");
            const Vector3f place = arena.first("minecraft:zombie_pigman")->getPosition();
            require(std::abs(place.x - 4.5f) < 0.01f && std::abs(place.y - 64.1f) < 0.01f
                            && std::abs(place.z - 1.5f) < 0.01f,
                    "a zombified piglin did not appear in front of its portal");
        }
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        groupAnger();
        portalsLetThemOut();
        wolvesShareTheirPrey();
        pigStruckByLightning();
        babyPigStruckByLightning();
        piglinZombifiesWithItsSound();
    } catch (const std::exception &error) {
        std::cout << "FAILED: " << error.what() << std::endl;
        return 1;
    }

    std::cout << "zombified piglin tests passed" << std::endl;
    return 0;
}
