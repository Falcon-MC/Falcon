#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/HopperBlockActor.h"
#include "World/Level/Block/Actor/JukeboxBlockActor.h"
#include "World/Level/Block/ChestBlock.h"
#include "World/Level/Block/JukeboxBlock.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/LevelSoundEventIds.h"
#include "World/Level/Storage/Loot/LootContext.h"
#include "World/Level/Storage/Loot/LootItems.h"
#include "World/Level/Storage/Loot/LootTableRegistry.h"
#include "World/Level/WorldManager.h"

#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
    const Vector3i JUKEBOX(4, 100, 4);
    const Vector3i PLAYLIST(8, 100, 8);
    const char *const FLURRY = "minecraft:music_disc_flurry";

    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    ItemStack item(ServerNetworkHandler &server, const char *name, int count = 1) {
        ItemStack result = server.createItemStack(name, count);
        require(!result.isAir(), "missing item definition");
        return result;
    }

    void checkSongs(ServerNetworkHandler &server) {
        const JukeboxBlockActor::Song *thirteen = JukeboxBlockActor::findSong(item(server, "minecraft:music_disc_13"));
        const JukeboxBlockActor::Song *five = JukeboxBlockActor::findSong(item(server, "minecraft:music_disc_5"));
        const JukeboxBlockActor::Song *bounce = JukeboxBlockActor::findSong(item(server, "minecraft:music_disc_bounce"));
        require(thirteen != nullptr && thirteen->mComparatorSignal == 1 && thirteen->mSeconds == 178.0f,
                "wrong song for 13");
        require(five != nullptr && five->mComparatorSignal == 15 && bounce != nullptr
                        && bounce->mComparatorSignal == 8 && bounce->mSeconds == 234.0f,
                "wrong song for 5 or bounce");
        require(JukeboxBlockActor::soundOf(*thirteen) == "record.13", "wrong record sound");
        require(JukeboxBlockActor::findSong(item(server, "minecraft:diamond")) == nullptr, "a diamond played");

        const JukeboxBlockActor::Song *flurry = JukeboxBlockActor::findSong(item(server, FLURRY));
        require(flurry != nullptr && flurry->mComparatorSignal == 7 && flurry->mSeconds == 154.0f
                        && JukeboxBlockActor::soundOf(*flurry) == "record.flurry"
                        && LevelSoundEventIds::fromName("record.flurry") == 618,
                "wrong song for flurry");
    }

    // the igloo chest has a 30% pool of its own for the disc
    void checkIglooLoot(ServerNetworkHandler &server) {
        const LootTable *loot = LootTableRegistry::getInstance().get("loot_tables/chests/igloo_chest.json");
        require(loot != nullptr, "no igloo chest loot table");
        std::mt19937 random(5);
        int discs = 0;
        for (int chest = 0; chest < 1000; ++chest) {
            LootContext context(random);
            for (const LootDrop &drop: loot->roll(context)) {
                if (drop.mIdentifier != FLURRY)
                    continue;
                require(!LootItems::toItemStack(server, drop).isAir(), "the igloo disc made no item");
                ++discs;
            }
        }
        require(discs > 250 && discs < 350, "the igloo chest did not give flurry about 30% of the time");
    }

    void checkPlayer(ServerNetworkHandler &server, Level &level, const JukeboxBlock &block) {
        level.setBlock(JUKEBOX, BlockState("minecraft:jukebox"), false);
        const NetworkIdentifier id;
        ServerPlayer &player = server.getPlayers().try_emplace(id, id, 4006).first->second;
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        player.moveToLevel(level);
        player.setPosition(Vector3f(4.5f, 101.0f, 6.5f));
        player.getInventory().setItemInHand(item(server, "minecraft:music_disc_cat", 2));

        const BlockState state = level.getBlockState(JUKEBOX.x, JUKEBOX.y, JUKEBOX.z);
        require(block.onInteract(server, player, JUKEBOX, state), "the jukebox refused a record");
        JukeboxBlockActor *jukebox = level.getBlockActors().find<JukeboxBlockActor>(JUKEBOX);
        require(jukebox != nullptr && jukebox->isPlaying() && jukebox->getRecord().mCount == 1
                        && player.getInventory().getItemInHand().mCount == 1,
                "the record did not go in alone and play");
        require(block.getComparatorSignal(level, JUKEBOX, state) == 2
                        && block.getEmittedSignal(level, JUKEBOX, state, 0, false) == RedstoneSystem::MAX_SIGNAL
                        && block.getEmittedSignal(level, JUKEBOX, state, 0, true) == 0,
                "wrong comparator or redstone output while playing");

        const size_t items = server.getItemEntities().size();
        require(block.onInteract(server, player, JUKEBOX, state), "the jukebox kept its record");
        require(jukebox->getRecord().isAir() && !jukebox->isPlaying() && server.getItemEntities().size() == items + 1
                        && block.getComparatorSignal(level, JUKEBOX, state) == 0
                        && block.getEmittedSignal(level, JUKEBOX, state, 0, false) == 0,
                "ejecting did not drop the record and stop");

        player.getInventory().setItemInHand(item(server, "minecraft:diamond"));
        require(!block.onInteract(server, player, JUKEBOX, state), "a diamond went into the jukebox");
    }

    void checkStopSound(ServerNetworkHandler &server, Level &level) {
        level.setOwner(&server);
        const Vector3i position(6, 100, 4);
        level.setBlock(position, BlockState("minecraft:jukebox"), false);
        JukeboxBlockActor &jukebox = level.getBlockActors().getOrCreate<JukeboxBlockActor>(position);
        size_t stops = 0;
        auto &sound = server.getEventBus().before().mWorldSound;
        const uint32_t listener = sound.subscribe([&](WorldEffectBeforeEvent &event) {
            const auto *packet = dynamic_cast<const LevelSoundEventPacket *>(&event.mPacket);
            if (packet == nullptr || packet->mSound != "record.null")
                return;
            require(packet->mPosition.x == 6.5f && packet->mPosition.y == 100.5f && packet->mPosition.z == 4.5f,
                    "the stop sound was sent from the wrong jukebox position");
            ++stops;
        });

        jukebox.setRecord(item(server, "minecraft:music_disc_cat"), true);
        jukebox.play(server);
        jukebox.eject(server);
        const size_t afterEject = stops;
        jukebox.setRecord(item(server, "minecraft:music_disc_cat"), true);
        jukebox.play(server);
        level.setBlock(position, BlockState("minecraft:air"), false);
        sound.unsubscribe(listener);
        require(afterEject == 1, "ejecting a disc sent no stop sound");
        require(stops == 2, "removing a playing jukebox sent no stop sound");
    }

    void checkSongEnd(ServerNetworkHandler &server, Level &level) {
        JukeboxBlockActor &jukebox = level.getBlockActors().getOrCreate<JukeboxBlockActor>(JUKEBOX);
        jukebox.setRecord(item(server, "minecraft:music_disc_11"), true);
        jukebox.tick(server);
        require(jukebox.isPlaying() && !jukebox.canTakeFromSlot(0), "a hopper could take a playing record");
        // 71 seconds: the once-a-second check at 1420 ticks is not past it yet, the one at 1440 is
        for (int tick = 1; tick < 72 * 20; ++tick)
            jukebox.tick(server);
        require(jukebox.isPlaying(), "the song ended early");
        jukebox.tick(server);
        require(!jukebox.isPlaying() && jukebox.canTakeFromSlot(0) && !jukebox.getRecord().isAir(),
                "the song did not end after its length");

        Tag saved = jukebox.saveNbt();
        JukeboxBlockActor loaded;
        loaded.loadNbt(saved, server.getCodecContext());
        require(!loaded.getRecord().isAir() && !loaded.isPlaying() && !saved.contains("TicksPlaying"),
                "a finished record did not load as finished");

        jukebox.setRecord(item(server, "minecraft:music_disc_11"), true);
        jukebox.tick(server);
        for (int tick = 0; tick < 607; ++tick)
            jukebox.tick(server);
        const Tag playing = jukebox.saveNbt();
        require(playing.contains("TicksPlaying", Tag::Type::Long) && playing.getLong("TicksPlaying") == 607
                        && playing.getByte("FinishedRecording", 1) == 0
                        && jukebox.getSpawnCompound().contains("TicksPlaying", Tag::Type::Long),
                "a playing song did not save its ticks as a long");
        const auto resumes = [&](const Tag &data) {
            JukeboxBlockActor resumed;
            resumed.loadNbt(data, server.getCodecContext());
            return resumed.isPlaying() && resumed.saveNbt().getLong("TicksPlaying") == data.getLong("TicksPlaying");
        };
        const auto withTicks = [&](int64_t ticks, bool finished) {
            Tag data = playing;
            data.putLong("TicksPlaying", ticks);
            data.putByte("FinishedRecording", finished ? 1 : 0);
            return data;
        };
        require(resumes(playing) && resumes(withTicks(71 * 20 + 19, false)),
                "a song saved while playing did not resume");
        require(!resumes(withTicks(72 * 20, false)) && !resumes(withTicks(607, true)),
                "a song saved past its end or finished resumed");
        Tag shortTicks = playing;
        shortTicks.putInt("TicksPlaying", 607);
        require(!resumes(shortTicks), "TicksPlaying as an int resumed a song");
        jukebox.eject(server);
    }

    void checkHopper(ServerNetworkHandler &server, Level &level) {
        JukeboxBlockActor &jukebox = level.getBlockActors().getOrCreate<JukeboxBlockActor>(JUKEBOX);
        require(!jukebox.canHoldInSlot(0, item(server, "minecraft:diamond"))
                        && jukebox.canHoldInSlot(0, item(server, "minecraft:music_disc_wait")),
                "the jukebox took the wrong items");
        require(HopperBlockActor::addOne(jukebox, item(server, "minecraft:music_disc_wait")),
                "a hopper could not put a record in");
        require(!jukebox.canTakeFromSlot(0), "a hopper could take a record before it played");
        jukebox.tick(server);
        require(jukebox.isPlaying() && !jukebox.canHoldInSlot(0, item(server, "minecraft:music_disc_13")),
                "a hopper's record did not play or a second one fit");
    }

    bool holds(const ItemStack &stack, const char *name) {
        return !stack.isAir() && stack.mDefinition->getIdentifier() == name;
    }

    // a chest above plays its discs in slot order, takes each finished one back and loops; ejecting skips ahead
    void checkPlaylist(ServerNetworkHandler &server, Level &level) {
        const Vector3i above(PLAYLIST.x, PLAYLIST.y + 1, PLAYLIST.z);
        level.setBlock(PLAYLIST, BlockState("minecraft:jukebox"), false);
        level.setBlock(above, VanillaBlocks::CHEST().toBlockState(), false);
        Container &chest = *ChestBlock::getOrCreate(level, above).getContainer();
        chest.setContainerItem(1, item(server, "minecraft:diamond"));
        chest.setContainerItem(2, item(server, "minecraft:music_disc_11"));
        chest.setContainerItem(5, item(server, "minecraft:music_disc_13"));
        JukeboxBlockActor &jukebox = level.getBlockActors().getOrCreate<JukeboxBlockActor>(PLAYLIST);

        jukebox.tick(server);
        require(jukebox.isPlaying() && holds(jukebox.getRecord(), "minecraft:music_disc_11")
                        && jukebox.getPlaylistPosition() == 2 && chest.getContainerItem(2).isAir(),
                "an empty jukebox did not take the first disc of the chest");
        require(jukebox.saveNbt().getInt("PlaylistPosition", -1) == 2, "the playlist position was not saved");
        JukeboxBlockActor loaded;
        loaded.loadNbt(jukebox.saveNbt(), server.getCodecContext());
        require(loaded.getPlaylistPosition() == 2, "the playlist position did not load");

        // the once-a-second end check: disc 11 (71 s) ends at 72 s, disc 13 (178 s) at 179 s
        for (int tick = 0; tick < 72 * 20; ++tick)
            jukebox.tick(server);
        // the finished disc takes the slot of the one it is swapped with: the discs move, the order heard does not
        require(jukebox.isPlaying() && holds(jukebox.getRecord(), "minecraft:music_disc_13")
                        && jukebox.getPlaylistPosition() == 5
                        && holds(chest.getContainerItem(5), "minecraft:music_disc_11")
                        && chest.getContainerItem(2).isAir()
                        && holds(chest.getContainerItem(1), "minecraft:diamond"),
                "a finished disc was not swapped for the next one");

        for (int tick = 0; tick < 179 * 20; ++tick)
            jukebox.tick(server);
        require(holds(jukebox.getRecord(), "minecraft:music_disc_11") && jukebox.getPlaylistPosition() == 5
                        && holds(chest.getContainerItem(5), "minecraft:music_disc_13"),
                "the playlist did not loop back to the first disc");

        jukebox.eject(server);
        jukebox.tick(server);
        require(jukebox.isPlaying() && holds(jukebox.getRecord(), "minecraft:music_disc_13")
                        && chest.getContainerItem(5).isAir(),
                "ejecting did not skip to the next disc");

        for (int tick = 0; tick < 179 * 20; ++tick)
            jukebox.tick(server);
        require(jukebox.isPlaying() && holds(jukebox.getRecord(), "minecraft:music_disc_13")
                        && jukebox.getPlaylistPosition() == -1 && !jukebox.saveNbt().contains("PlaylistPosition"),
                "with no disc left in the chest the record did not play again");

        // a double chest is no single container: the jukebox no longer reads it
        jukebox.eject(server);
        chest.setContainerItem(3, item(server, "minecraft:music_disc_cat"));
        const Vector3i beside(above.x + 1, above.y, above.z);
        level.setBlock(beside, VanillaBlocks::CHEST().toBlockState(), false);
        ChestBlock::getOrCreate(level, beside);
        ChestBlock::pair(level, above);
        require(ChestBlock::getOrCreate(level, above).isPaired(), "the test chests did not pair");
        jukebox.tick(server);
        require(jukebox.getRecord().isAir(), "a double chest fed the jukebox");
    }
}

int main() {
    try {
        ServerNetworkHandler server("Jukebox", "", 1);
        Level &level = server.getWorlds().getDefault().getOverworld();
        level.insertChunk(LevelChunk(0, 0));
        const auto *block = VanillaBlocks::getAs<JukeboxBlock>("minecraft:jukebox");
        require(block != nullptr, "the jukebox block was not registered");
        checkSongs(server);
        checkIglooLoot(server);
        checkPlayer(server, level, *block);
        checkStopSound(server, level);
        checkSongEnd(server, level);
        checkHopper(server, level);
        checkPlaylist(server, level);
    } catch (const std::exception &error) {
        std::clog << "Jukebox regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
