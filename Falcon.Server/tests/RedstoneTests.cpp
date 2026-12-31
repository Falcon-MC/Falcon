#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelSoundEventPacket.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/ItemStack.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/Actor/ChestBlockActor.h"
#include "World/Level/Block/Actor/CommandBlockActor.h"
#include "World/Level/Block/Actor/ContainerBlockActor.h"
#include "World/Level/Block/Actor/CopperGolemStatueBlockActor.h"
#include "World/Level/Block/Actor/HopperBlockActor.h"
#include "World/Level/Block/Actor/ItemFrameBlockActor.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/DetectorRailBlock.h"
#include "World/Level/Block/LightningRodBlock.h"
#include "World/Level/Block/Circuit/CircuitSystem.h"
#include "World/Level/Block/Systems/DetectorSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Actor/ServerActor.h"
#include "World/Inventory/Container.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
    const Vector3i ORIGIN(8, 64, 8);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState withInt(Block block, const char *key, int value) {
        BlockState state = block.toBlockState();
        state.mStates.putInt(key, value);
        return state;
    }

    struct RedstoneFixture {
        ServerNetworkHandler mOwner{"Redstone", "", 1};
        World &mWorld = mOwner.getWorlds().getDefault();
        Level &mLevel;

        // `chunks` loaded chunks in a row along x from chunk 0, 0, all ticking
        explicit RedstoneFixture(int chunks = 1) : mLevel(mWorld.getLevel(DimensionType::Overworld)) {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            std::vector<int64_t> columns;
            for (int chunk = 0; chunk < chunks; ++chunk) {
                columns.push_back(BlockTickingQueue::column(chunk, 0));
                mLevel.getChunk(chunk, 0);
            }
            mLevel.setActiveColumns(columns);
            for (int x = 0; x < 16 * chunks; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 72; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }
        }

        // the server's order: the circuit, the scheduled ticks, then the components hear their strength
        void run(int ticks) {
            for (int tick = 0; tick < ticks; ++tick) {
                RedstoneSystem::tickCircuit(mOwner, mLevel);
                mLevel.tickBlockUpdates();
                RedstoneSystem::tick(mOwner, mLevel);
            }
        }

        void set(const Vector3i &position, const BlockState &state) {
            mLevel.setBlockState(position.x, position.y, position.z, state);
        }

        BlockState at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z);
        }

        int signal(const Vector3i &position) {
            const BlockState state = at(position);
            const Block *block = VanillaBlocks::fromIdentifier(state.mName);
            require(block != nullptr, state.mName + " has no block class");
            return block->getComparatorSignal(mLevel, position, state);
        }
    };

    void stateSignals() {
        RedstoneFixture fixture;

        const int cake[7] = {14, 12, 10, 8, 6, 4, 2};
        for (int bites = 0; bites <= 6; ++bites) {
            fixture.set(ORIGIN, withInt(VanillaBlocks::CAKE(), "bite_counter", bites));
            require(fixture.signal(ORIGIN) == cake[bites], "a cake did not lose two per slice");
        }

        for (int level = 0; level <= 8; ++level) {
            fixture.set(ORIGIN, withInt(VanillaBlocks::COMPOSTER(), "composter_fill_level", level));
            require(fixture.signal(ORIGIN) == level, "a composter did not give its fill level");
        }

        const int cauldron[7] = {0, 1, 1, 2, 2, 3, 3};
        for (int level = 0; level <= 6; ++level) {
            fixture.set(ORIGIN, withInt(VanillaBlocks::CAULDRON(), "fill_level", level));
            require(fixture.signal(ORIGIN) == cauldron[level], "a cauldron did not give half its fill level");
        }

        const int anchor[5] = {0, 3, 7, 11, 15};
        for (int charge = 0; charge <= 4; ++charge) {
            fixture.set(ORIGIN, withInt(VanillaBlocks::RESPAWN_ANCHOR(), "respawn_anchor_charge", charge));
            require(fixture.signal(ORIGIN) == anchor[charge], "a respawn anchor did not scale its charge to 15");
        }

        BlockState frame = VanillaBlocks::END_PORTAL_FRAME().toBlockState();
        frame.mStates.putByte("end_portal_eye_bit", 0);
        fixture.set(ORIGIN, frame);
        require(fixture.signal(ORIGIN) == 0, "an empty end portal frame gave a signal");
        frame.mStates.putByte("end_portal_eye_bit", 1);
        fixture.set(ORIGIN, frame);
        require(fixture.signal(ORIGIN) == 15, "an end portal frame with an eye did not give 15");

        fixture.set(ORIGIN, VanillaBlocks::STONE().toBlockState());
        require(fixture.signal(ORIGIN) == -1, "stone gave a comparator signal");
    }

    void containerSignals() {
        RedstoneFixture fixture;

        fixture.set(ORIGIN, VanillaBlocks::HOPPER().toBlockState());
        HopperBlockActor &hopper = fixture.mLevel.getBlockActors().getOrCreate<HopperBlockActor>(ORIGIN);
        require(fixture.signal(ORIGIN) == 0, "an empty hopper gave a signal");

        hopper.getContainer()->setContainerItem(0, fixture.mOwner.createItemStack("minecraft:dirt", 1));
        require(fixture.signal(ORIGIN) == 1, "one item in a hopper did not give 1");

        hopper.getContainer()->setContainerItem(0, fixture.mOwner.createItemStack("minecraft:dirt", 64));
        require(fixture.signal(ORIGIN) == 3, "a full stack in one of five hopper slots did not give 3");

        for (int slot = 0; slot < 5; ++slot)
            hopper.getContainer()->setContainerItem(slot, fixture.mOwner.createItemStack("minecraft:dirt", 64));
        require(fixture.signal(ORIGIN) == 15, "a full hopper did not give 15");

        const Vector3i chestPosition(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z);
        fixture.set(chestPosition, VanillaBlocks::CHEST().toBlockState());
        ChestBlockActor &chest = fixture.mLevel.getBlockActors().getOrCreate<ChestBlockActor>(chestPosition);
        chest.getContainer()->setContainerItem(0, fixture.mOwner.createItemStack("minecraft:ender_pearl", 16));
        require(fixture.signal(chestPosition) == 1, "a full stack of sixteen in a chest did not give 1");
    }

    void comparatorThroughBlock() {
        RedstoneFixture fixture;

        const Vector3i solid(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
        const Vector3i hopperPosition(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z);
        fixture.set(solid, VanillaBlocks::STONE().toBlockState());
        fixture.set(hopperPosition, VanillaBlocks::HOPPER().toBlockState());
        HopperBlockActor &hopper = fixture.mLevel.getBlockActors().getOrCreate<HopperBlockActor>(hopperPosition);
        for (int slot = 0; slot < 5; ++slot)
            hopper.getContainer()->setContainerItem(slot, fixture.mOwner.createItemStack("minecraft:dirt", 64));

        BlockState comparator = VanillaBlocks::UNPOWERED_COMPARATOR().toBlockState();
        comparator.mStates.putString("minecraft:cardinal_direction", "east");
        fixture.set(ORIGIN, comparator);
        fixture.run(6);
        require(RedstoneSystem::getComparatorOutput(fixture.mLevel, ORIGIN) == 15,
                "a comparator did not read a full hopper through a solid block");

        fixture.set(solid, BlockState(BlockNames::AIR));
        fixture.run(6);
        require(RedstoneSystem::getComparatorOutput(fixture.mLevel, ORIGIN) == 0,
                "a comparator read a hopper two blocks away through air");
    }

    void comparatorReload() {
        RedstoneFixture fixture;

        fixture.set(Vector3i(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z), VanillaBlocks::STONE().toBlockState());
        const Vector3i hopperPosition(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z);
        fixture.set(hopperPosition, VanillaBlocks::HOPPER().toBlockState());
        HopperBlockActor &hopper = fixture.mLevel.getBlockActors().getOrCreate<HopperBlockActor>(hopperPosition);
        for (int slot = 0; slot < 5; ++slot)
            hopper.getContainer()->setContainerItem(slot, fixture.mOwner.createItemStack("minecraft:dirt", 64));

        BlockState comparator = VanillaBlocks::UNPOWERED_COMPARATOR().toBlockState();
        comparator.mStates.putString("minecraft:cardinal_direction", "east");
        fixture.set(ORIGIN, comparator);

        // a reload rebuilds the circuit from the blocks
        LevelChunk saved = fixture.mLevel.extractChunk(0, 0);
        fixture.mLevel.insertChunk(std::move(saved));
        fixture.run(6);

        require(fixture.signal(hopperPosition) == 15, "the reloaded hopper did not retain its full inventory");
        const int output = RedstoneSystem::getComparatorOutput(fixture.mLevel, ORIGIN);
        require(output == 15, "a reloaded comparator restored output " + std::to_string(output));
        require(fixture.at(ORIGIN).mName == BlockNames::POWERED_COMPARATOR,
                "a reloaded comparator did not restore its lit state");
    }

    // two powered repeaters into the sides of a repeater, then of a comparator: broken, it leaves no trace in them
    void sideInputsForgetWhatIsBroken() {
        const auto facing = [](Block block, const char *direction) {
            BlockState state = block.toBlockState();
            state.mStates.putString("minecraft:cardinal_direction", direction);
            return state;
        };
        const BlockState air(BlockNames::AIR);
        for (const BlockState &middle: {facing(VanillaBlocks::UNPOWERED_REPEATER(), "north"),
                                        facing(VanillaBlocks::UNPOWERED_COMPARATOR(), "north")}) {
            RedstoneFixture fixture;
            const CircuitSystem &circuit = RedstoneSystem::circuitOf(fixture.mLevel);
            const Vector3i east(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
            const Vector3i west(ORIGIN.x - 1, ORIGIN.y, ORIGIN.z);
            fixture.set(ORIGIN, middle);
            fixture.set(east, facing(VanillaBlocks::UNPOWERED_REPEATER(), "east"));
            fixture.set(west, facing(VanillaBlocks::UNPOWERED_REPEATER(), "west"));
            fixture.set(Vector3i(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.set(Vector3i(ORIGIN.x - 2, ORIGIN.y, ORIGIN.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.run(12);

            const auto linked = [&](const Vector3i &position) {
                const BaseCircuitComponent *side = circuit.getComponent(position);
                require(side != nullptr, "a repeater has no circuit component");
                return !side->getDestinations().empty();
            };
            require(linked(east) && linked(west), "the repeaters do not reach the sides of " + middle.mName);
            fixture.set(ORIGIN, air);
            fixture.run(4);
            require(!linked(east) && !linked(west), "a broken " + middle.mName + " is still held by its sides");
            fixture.set(east, air);
            fixture.set(west, air);
            fixture.run(4);
        }
    }

    void comparatorStateIsLevelScoped() {
        RedstoneFixture fixture;
        Level other("Other", 4, 0, DimensionType::Overworld);

        BlockState comparator = VanillaBlocks::UNPOWERED_COMPARATOR().toBlockState();
        fixture.set(ORIGIN, comparator);
        fixture.run(4);
        require(RedstoneSystem::circuitOf(fixture.mLevel).getComponent(ORIGIN) != nullptr,
                "a placed comparator got no circuit component");
        require(RedstoneSystem::circuitOf(other).getComponent(ORIGIN) == nullptr,
                "one world's comparator leaked into another world");
    }

    void lightningRod() {
        RedstoneFixture fixture;

        BlockState rod = BlockState(BlockNames::EXPOSED_LIGHTNING_ROD);
        rod.mStates.putInt("facing_direction", RedstoneFace::UP);
        rod.mStates.putByte("powered_bit", 0);
        fixture.set(ORIGIN, rod);

        const std::optional<Vector3i> found = LightningRodBlock::findAttractingRod(
                fixture.mLevel, Vector3i(ORIGIN.x + 3, ORIGIN.y, ORIGIN.z + 2));
        require(found.has_value() && *found == ORIGIN, "an open lightning rod did not attract the bolt");

        LightningRodBlock::onLightningHit(fixture.mOwner, fixture.mLevel, ORIGIN);
        const BlockState hit = fixture.at(ORIGIN);
        require(hit.mName == BlockNames::LIGHTNING_ROD, "a struck exposed rod kept its oxidation");
        require(hit.mStates.getByte("powered_bit", 0) == 1, "a struck rod was not powered");

        const Block *block = VanillaBlocks::fromIdentifier(BlockNames::LIGHTNING_ROD);
        require(block != nullptr, "the lightning rod has no block class");
        require(block->getEmittedSignal(fixture.mLevel, ORIGIN, hit, RedstoneFace::NORTH, false) == 15
                        && block->getEmittedSignal(fixture.mLevel, ORIGIN, hit, RedstoneFace::NORTH, true) == 0
                        && block->getEmittedSignal(fixture.mLevel, ORIGIN, hit, RedstoneFace::UP, true) == 15,
                "a struck rod did not give 15 around and charge only its support");

        block->onScheduledUpdate(fixture.mOwner, fixture.mLevel, ORIGIN, hit);
        require(fixture.at(ORIGIN).mStates.getByte("powered_bit", 0) == 0, "a rod stayed powered after its tick");

        fixture.set(Vector3i(ORIGIN.x, ORIGIN.y + 3, ORIGIN.z), VanillaBlocks::STONE().toBlockState());
        require(!LightningRodBlock::findAttractingRod(fixture.mLevel, ORIGIN).has_value(),
                "a covered lightning rod attracted the bolt");
    }

    void hopperLock() {
        RedstoneFixture fixture;

        fixture.set(ORIGIN, VanillaBlocks::HOPPER().toBlockState());
        const Block *block = VanillaBlocks::fromIdentifier(BlockNames::HOPPER);
        require(block != nullptr, "the hopper has no block class");

        const Vector3i source(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
        fixture.run(4);
        fixture.set(source, VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.run(4);
        require(fixture.at(ORIGIN).mStates.getByte("toggle_bit", 0) == 1, "a powered hopper was not locked");

        fixture.set(source, BlockState(BlockNames::AIR));
        fixture.run(4);
        require(fixture.at(ORIGIN).mStates.getByte("toggle_bit", 0) == 0, "an unpowered hopper stayed locked");
    }

    // the game's hopper takes the first update a new block gets: placed beside power, it starts locked
    void hopperPlacedPowered() {
        RedstoneFixture fixture;

        fixture.set(ORIGIN, VanillaBlocks::HOPPER().toBlockState());
        fixture.run(4);
        require(fixture.at(ORIGIN).mStates.getByte("toggle_bit", 0) == 0, "a hopper placed without power was locked");

        const Vector3i placed(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z);
        fixture.set(Vector3i(ORIGIN.x + 3, ORIGIN.y, ORIGIN.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(placed, VanillaBlocks::HOPPER().toBlockState());
        fixture.run(4);
        require(fixture.at(placed).mStates.getByte("toggle_bit", 0) == 1,
                "a hopper placed beside a redstone block was not locked");
    }

    // a door, trapdoor or fence gate placed beside power stays as placed: the trapdoor's first circuit update is
    // skipped, and doors and gates ignore theirs. The next rising edge opens it
    void openablePlacedPowered() {
        const auto open = [](RedstoneFixture &fixture, const Vector3i &position) {
            return fixture.at(position).mStates.getByte("open_bit", 0) != 0;
        };
        const Vector3i power(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
        const auto edge = [&power](RedstoneFixture &fixture) {
            fixture.set(power, BlockState(BlockNames::AIR));
            fixture.run(6);
            fixture.set(power, VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.run(6);
        };

        {
            RedstoneFixture fixture;
            const Vector3i upper(ORIGIN.x, ORIGIN.y + 1, ORIGIN.z);
            BlockState door = VanillaBlocks::IRON_DOOR().toBlockState();
            door.mStates.putByte("upper_block_bit", 0);
            BlockState top = door;
            top.mStates.putByte("upper_block_bit", 1);
            fixture.set(power, VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.run(4);
            fixture.set(ORIGIN, door);
            fixture.set(upper, top);
            fixture.run(6);
            require(!open(fixture, ORIGIN) && !open(fixture, upper), "a door placed beside a redstone block opened");
            edge(fixture);
            require(open(fixture, ORIGIN) && open(fixture, upper),
                    "a door placed beside a redstone block ignored the next rising edge");
        }

        const BlockState placed[] = {VanillaBlocks::IRON_TRAPDOOR().toBlockState(),
                                     VanillaBlocks::FENCE_GATE().toBlockState()};
        for (const BlockState &state: placed) {
            RedstoneFixture fixture;
            fixture.set(power, VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.run(4);
            fixture.set(ORIGIN, state);
            fixture.run(6);
            require(!open(fixture, ORIGIN), state.mName + " placed beside a redstone block opened");
            edge(fixture);
            require(open(fixture, ORIGIN), state.mName + " placed beside a redstone block ignored the next rising edge");
        }
    }

    // a chunk load rebuilds the circuit: a hopper takes that first update, a trapdoor skips it and keeps its
    // saved state
    void circuitReload() {
        RedstoneFixture fixture;
        const auto withByte = [](const Block &block, const char *key, int8_t value) {
            BlockState state = block.toBlockState();
            state.mStates.putByte(key, value);
            return state;
        };
        const auto byte = [&fixture](const Vector3i &position, const char *key) {
            return fixture.at(position).mStates.getByte(key, 0);
        };
        const Vector3i lockedHopper(2, 64, 2);
        const Vector3i freeHopper(2, 64, 6);
        const Vector3i shutTrapdoor(10, 64, 2);
        const Vector3i openTrapdoor(10, 64, 6);
        // saved in the wrong state for the power around them
        fixture.set(lockedHopper, withByte(VanillaBlocks::HOPPER(), "toggle_bit", 0));
        fixture.set(Vector3i(lockedHopper.x + 1, 64, lockedHopper.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(freeHopper, withByte(VanillaBlocks::HOPPER(), "toggle_bit", 1));
        fixture.set(shutTrapdoor, withByte(VanillaBlocks::IRON_TRAPDOOR(), "open_bit", 0));
        fixture.set(Vector3i(shutTrapdoor.x + 1, 64, shutTrapdoor.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(openTrapdoor, withByte(VanillaBlocks::IRON_TRAPDOOR(), "open_bit", 1));
        const Vector3i firedDispenser(6, 64, 2);
        const Vector3i newDispenser(6, 64, 6);
        fixture.set(firedDispenser, withByte(VanillaBlocks::DISPENSER(), "triggered_bit", 1));
        fixture.set(Vector3i(firedDispenser.x + 1, 64, firedDispenser.z),
                    VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(newDispenser, withByte(VanillaBlocks::DISPENSER(), "triggered_bit", 0));
        fixture.set(Vector3i(newDispenser.x + 1, 64, newDispenser.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        LevelChunk saved = fixture.mLevel.extractChunk(0, 0);
        fixture.mLevel.insertChunk(std::move(saved));
        // tick by tick, so the dispensers are seen between the circuit's first update and the four-tick delay
        bool refired = false;
        bool fired = false;
        for (int tick = 0; tick < 8; ++tick) {
            fixture.run(1);
            refired = refired || fixture.mLevel.isUpdateScheduled(firedDispenser);
            fired = fired || (byte(newDispenser, "triggered_bit") == 1 && fixture.mLevel.isUpdateScheduled(newDispenser));
        }
        require(!refired && byte(firedDispenser, "triggered_bit") == 1,
                "a dispenser held by steady power fired again after a chunk load");
        require(fired, "a dispenser powered while saved untriggered did not fire after a chunk load");

        require(byte(lockedHopper, "toggle_bit") == 1, "a powered hopper was not locked after a chunk load");
        require(byte(freeHopper, "toggle_bit") == 0, "an unpowered hopper stayed locked after a chunk load");
        require(byte(shutTrapdoor, "open_bit") == 0, "a shut trapdoor beside power opened after a chunk load");
        require(byte(openTrapdoor, "open_bit") == 1, "an open unpowered trapdoor shut after a chunk load");
    }


    // a hopper on a chunk's edge powered from the next chunk: it keeps its state while that chunk is away, and
    // locks once it loads
    void circuitReloadAtBorder() {
        RedstoneFixture fixture(2);
        const Vector3i locked(15, 64, 4);
        const Vector3i free(15, 64, 10);
        BlockState hopper = VanillaBlocks::HOPPER().toBlockState();
        hopper.mStates.putByte("toggle_bit", 1);
        fixture.set(locked, hopper);
        hopper.mStates.putByte("toggle_bit", 0);
        fixture.set(free, hopper);
        fixture.set(Vector3i(16, 64, 4), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(Vector3i(16, 64, 10), VanillaBlocks::REDSTONE_BLOCK().toBlockState());

        LevelChunk east = fixture.mLevel.extractChunk(1, 0);
        LevelChunk home = fixture.mLevel.extractChunk(0, 0);
        fixture.mLevel.insertChunk(std::move(home));
        fixture.run(6);
        require(fixture.at(locked).mStates.getByte("toggle_bit", 0) == 1,
                "a hopper powered from an unloaded chunk was unlocked");

        fixture.mLevel.insertChunk(std::move(east));
        fixture.run(6);
        require(fixture.at(locked).mStates.getByte("toggle_bit", 0) == 1
                        && fixture.at(free).mStates.getByte("toggle_bit", 0) == 1,
                "a hopper was not locked once the chunk powering it loaded");
    }

    // powered TNT ignites only while tntexplodes is on, as every other ignition
    void tntGameRule() {
        RedstoneFixture fixture;
        fixture.mLevel.getGameRules().setFromString("tntexplodes", "false");
        fixture.set(ORIGIN, VanillaBlocks::TNT().toBlockState());
        fixture.set(Vector3i(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.run(6);
        require(fixture.at(ORIGIN).mName == "minecraft:tnt", "powered TNT ignited with tntexplodes off");

        fixture.mLevel.getGameRules().setFromString("tntexplodes", "true");
        fixture.set(Vector3i(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z), BlockState(BlockNames::AIR));
        fixture.run(6);
        fixture.set(Vector3i(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.run(6);
        require(fixture.at(ORIGIN).mName != "minecraft:tnt", "powered TNT did not ignite with tntexplodes on");
    }

    void copperBulb() {
        RedstoneFixture fixture;

        fixture.set(ORIGIN, BlockState(BlockNames::COPPER_BULB));
        const Block *block = VanillaBlocks::fromIdentifier(BlockNames::COPPER_BULB);
        require(block != nullptr, "the copper bulb has no block class");

        const Vector3i source(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
        const auto pulse = [&](bool powered) {
            fixture.set(source, powered ? VanillaBlocks::REDSTONE_BLOCK().toBlockState() : BlockState(BlockNames::AIR));
            fixture.run(6);
        };
        const auto lit = [&]() { return fixture.at(ORIGIN).mStates.getByte("lit", 0) != 0; };

        pulse(true);
        require(lit() && fixture.at(ORIGIN).mStates.getByte("powered_bit", 0) == 1, "a powered bulb did not light");
        require(fixture.signal(ORIGIN) == 15, "a lit bulb did not give 15");

        pulse(false);
        require(lit() && fixture.at(ORIGIN).mStates.getByte("powered_bit", 0) == 0,
                "a bulb losing power did not stay lit");

        pulse(true);
        require(!lit(), "a second pulse did not turn the bulb off");
        require(fixture.signal(ORIGIN) == 0, "an unlit bulb gave a signal");
    }

    void detectorRail() {
        RedstoneFixture fixture;

        fixture.set(ORIGIN, VanillaBlocks::DETECTOR_RAIL().toBlockState());
        const auto powered = [&]() { return fixture.at(ORIGIN).mStates.getByte("rail_data_bit", 0) != 0; };
        const auto check = [&]() {
            DetectorRailBlock::checkPressed(fixture.mOwner, fixture.mLevel, ORIGIN, fixture.at(ORIGIN));
        };

        check();
        require(!powered(), "an empty detector rail was powered");

        ServerActor *minecart = fixture.mOwner.spawnActor(fixture.mLevel, "minecraft:chest_minecart",
                                                          Vector3f(8.5f, 64.0f, 8.5f));
        require(minecart != nullptr && minecart->isMinecart(), "a chest minecart did not spawn as a minecart");
        check();
        require(powered(), "a minecart on a detector rail did not power it");

        const Block *rail = VanillaBlocks::fromIdentifier(BlockNames::DETECTOR_RAIL);
        require(rail != nullptr, "the detector rail has no block class");
        const BlockState state = fixture.at(ORIGIN);
        require(rail->getEmittedSignal(fixture.mLevel, ORIGIN, state, RedstoneFace::NORTH, false) == 15
                        && rail->getEmittedSignal(fixture.mLevel, ORIGIN, state, RedstoneFace::NORTH, true) == 0
                        && rail->getEmittedSignal(fixture.mLevel, ORIGIN, state, RedstoneFace::UP, true) == 15,
                "a powered detector rail did not give 15 around and charge only the block below");

        require(fixture.signal(ORIGIN) == 0, "an empty chest minecart gave a signal");
        minecart->getEntityContainer()->setContainerItem(0, fixture.mOwner.createItemStack("minecraft:dirt", 64));
        require(fixture.signal(ORIGIN) == 1, "a stack in a chest minecart did not give 1");

        minecart->setPosition(Vector3f(8.5f, 64.0f, 12.5f));
        rail->onScheduledUpdate(fixture.mOwner, fixture.mLevel, ORIGIN, fixture.at(ORIGIN));
        require(!powered(), "a detector rail stayed powered after the minecart left");
    }

    // a hook clicks on and off with its wire, at both ends of the line
    void tripwireHookSounds() {
        RedstoneFixture fixture;
        const NetworkIdentifier id("listener", 9002);
        ServerPlayer &listener = fixture.mOwner.getPlayers().try_emplace(id, id, 9002).first->second;
        listener.moveToLevel(fixture.mLevel);
        listener.setPosition(Vector3f(2.5f, 64.0f, 2.5f));
        listener.setLoginState(ServerPlayer::LoginState::Spawned);
        listener.rememberSentChunk(0);
        std::vector<std::string> sounds;
        fixture.mOwner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::LevelSoundEvent)
                return false;
            ReadOnlyBinaryStream body(bytes);
            LevelSoundEventPacket packet;
            packet.readHeader(body);
            packet.read(body, fixture.mOwner.getCodecContext());
            sounds.push_back(packet.mSound);
            return false;
        });
        const auto heard = [&](const char *sound) { return std::count(sounds.begin(), sounds.end(), sound); };

        const Block hook = *VanillaBlocks::fromIdentifier("minecraft:tripwire_hook");
        const Vector3i wire(ORIGIN.x + 1, ORIGIN.y, ORIGIN.z);
        fixture.set(ORIGIN, withInt(hook, "direction", 3));
        fixture.set(wire, VanillaBlocks::fromIdentifier("minecraft:trip_wire")->toBlockState());
        fixture.set(Vector3i(ORIGIN.x + 2, ORIGIN.y, ORIGIN.z),
                    VanillaBlocks::fromIdentifier("minecraft:trip_wire")->toBlockState());
        fixture.set(Vector3i(ORIGIN.x + 3, ORIGIN.y, ORIGIN.z), withInt(hook, "direction", 1));

        ServerActor *cow = fixture.mOwner.spawnActor(fixture.mLevel, "minecraft:cow", Vector3f(9.5f, 64.0f, 8.5f));
        require(cow != nullptr, "no cow to trip the wire");
        DetectorSystem::tick(fixture.mOwner, fixture.mLevel);
        require(fixture.at(ORIGIN).mStates.getBool("powered_bit", false), "the tripped wire did not power the hook");
        require(heard(LevelSoundEvent::POWER_ON) == 2, "the hooks did not click on");

        cow->setPosition(Vector3f(2.5f, 64.0f, 12.5f));
        DetectorSystem::onWireScheduled(fixture.mOwner, fixture.mLevel, wire, fixture.at(wire));
        require(!fixture.at(ORIGIN).mStates.getBool("powered_bit", true), "the hook stayed powered");
        require(heard(LevelSoundEvent::POWER_OFF) == 2, "the hooks did not click off");
        fixture.mOwner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    BlockState block(const char *name) {
        const Block *found = VanillaBlocks::fromIdentifier(name);
        require(found != nullptr, std::string(name) + " has no block class");
        return found->toBlockState();
    }

    ItemStack oneOf(const char *name) {
        ItemStack item;
        item.mDefinition = std::make_shared<ItemDefinition>(name, 1, false, Tag());
        item.mCount = 1;
        return item;
    }

    Vector3i shifted(int x, int y, int z) {
        return Vector3i(ORIGIN.x + x, ORIGIN.y + y, ORIGIN.z + z);
    }

    int dust(RedstoneFixture &fixture, const Vector3i &position) {
        return fixture.at(position).mStates.getInt("redstone_signal", 0);
    }

    void blockEntitySignals() {
        RedstoneFixture fixture;

        for (int honey = 0; honey <= 5; ++honey) {
            BlockState hive = block("minecraft:beehive");
            hive.mStates.putInt("honey_level", honey);
            fixture.set(ORIGIN, hive);
            require(fixture.signal(ORIGIN) == honey, "a beehive did not give its honey level");
        }

        fixture.set(ORIGIN, block("minecraft:copper_golem_statue"));
        fixture.mLevel.getBlockActors().getOrCreate<CopperGolemStatueBlockActor>(ORIGIN).setPose(2);
        require(fixture.signal(ORIGIN) == 3, "a copper golem statue did not give its pose plus one");

        fixture.set(ORIGIN, block("minecraft:command_block"));
        fixture.mLevel.getBlockActors().getOrCreate<CommandBlockActor>(ORIGIN).mSuccessCount = 1;
        require(fixture.signal(ORIGIN) == 1, "a command block did not give its success count");

        fixture.set(ORIGIN, block("minecraft:oak_shelf"));
        ShelfBlockActor &shelf = fixture.mLevel.getBlockActors().getOrCreate<ShelfBlockActor>(ORIGIN);
        const ItemStack stone = oneOf("minecraft:stone");
        shelf.getInventory().setContainerItem(0, stone);
        shelf.getInventory().setContainerItem(2, stone);
        require(fixture.signal(ORIGIN) == 5, "a shelf did not give one bit per filled slot");

        BlockState frame = block("minecraft:frame");
        frame.mStates.putInt("facing_direction", RedstoneFace::EAST);
        fixture.set(ORIGIN, frame);
        ItemFrameBlockActor &framed = fixture.mLevel.getBlockActors().getOrCreate<ItemFrameBlockActor>(ORIGIN);
        require(fixture.signal(ORIGIN) == 0, "an empty item frame gave a signal");
        framed.setItem(stone);
        framed.setRotation(3);
        require(fixture.signal(ORIGIN) == 4, "an item frame did not give its rotation plus one");
        const Block &reader = *VanillaBlocks::fromIdentifier("minecraft:frame");
        require(reader.isReadByComparatorFrom(frame, RedstoneFace::EAST), "a frame is not read from behind");
        require(!reader.isReadByComparatorFrom(frame, RedstoneFace::WEST), "a frame is read from its front");
    }

    void platesFeelBoxes() {
        RedstoneFixture fixture;
        const auto signal = [&] { return dust(fixture, ORIGIN); };
        const Vector3f middle((float) ORIGIN.x + 0.5f, (float) ORIGIN.y, (float) ORIGIN.z + 0.5f);
        const ItemStack stone = oneOf("minecraft:stone");

        fixture.set(ORIGIN, block("minecraft:stone_pressure_plate"));
        fixture.mOwner.dropItem(fixture.mLevel, middle, stone, Vector3f(0.0f, 0.0f, 0.0f), 1000);
        fixture.run(4);
        require(signal() == 0, "a dropped item pressed a stone plate");

        fixture.set(ORIGIN, block("minecraft:wooden_pressure_plate"));
        fixture.run(4);
        require(signal() > 0, "a dropped item did not press a wooden plate");

        fixture.set(ORIGIN, block("minecraft:light_weighted_pressure_plate"));
        fixture.mOwner.dropItem(fixture.mLevel, middle, stone, Vector3f(0.0f, 0.0f, 0.0f), 1000);
        fixture.run(4);
        require(signal() == 2, "two items did not give a gold plate a signal of 2");

        // feet in the next block, the box over the plate
        const Vector3i edge = shifted(-4, 0, 0);
        fixture.set(edge, block("minecraft:stone_pressure_plate"));
        ServerActor *cow = fixture.mOwner.spawnActor(fixture.mLevel, "minecraft:cow",
                                                     Vector3f((float) edge.x + 1.2f, 64.0f, (float) edge.z + 0.5f));
        require(cow != nullptr, "no cow to press the plate");
        fixture.run(4);
        require(dust(fixture, edge) > 0, "a cow overlapping a plate did not press it");
    }

    // dust below a hopper or a piston steps up past it; dust on a hopper does not run down
    void dustPastHoppersAndPistons() {
        for (const char *name: {"minecraft:hopper", "minecraft:piston"}) {
            RedstoneFixture fixture;
            fixture.set(shifted(-1, 0, 0), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.set(ORIGIN, block("minecraft:redstone_wire"));
            // facing up: it has nothing but air to push
            BlockState above = block(name);
            if (above.mName == "minecraft:piston")
                above.mStates.putInt("facing_direction", RedstoneFace::UP);
            fixture.set(shifted(0, 1, 0), above);
            fixture.set(shifted(1, 0, 0), VanillaBlocks::STONE().toBlockState());
            fixture.set(shifted(1, 1, 0), block("minecraft:redstone_wire"));
            fixture.run(6);
            require(dust(fixture, ORIGIN) == 15, "dust beside a redstone block was not at 15");
            require(dust(fixture, shifted(1, 1, 0)) == 14, std::string("dust did not step up past a ") + name);
        }

        const auto below = [](const BlockState &support) {
            RedstoneFixture fixture;
            fixture.set(ORIGIN, support);
            fixture.set(shifted(0, 1, 0), block("minecraft:redstone_wire"));
            fixture.set(shifted(0, 1, 1), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
            fixture.set(shifted(1, 0, 0), block("minecraft:redstone_wire"));
            fixture.run(6);
            return dust(fixture, shifted(1, 0, 0));
        };
        require(below(VanillaBlocks::STONE().toBlockState()) == 14, "dust did not run down from stone");
        require(below(VanillaBlocks::HOPPER().toBlockState()) == 0, "dust ran down from a hopper");
    }

    // dust into an idle target charges it, and it powers what is behind like any solid block
    void idleTargetConducts() {
        RedstoneFixture fixture;
        fixture.set(shifted(-2, 0, 0), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.set(shifted(-1, 0, 0), block("minecraft:redstone_wire"));
        fixture.set(ORIGIN, block("minecraft:target"));
        fixture.set(shifted(1, 0, 0), block("minecraft:redstone_lamp"));
        fixture.run(6);
        require(fixture.at(shifted(1, 0, 0)).mName == "minecraft:lit_redstone_lamp",
                "power did not go through an idle target");
    }

    // a torch on a crafter gives it no power, a redstone block does
    void crafterIgnoresItsTorch() {
        RedstoneFixture fixture;
        fixture.set(ORIGIN, block("minecraft:crafter"));
        BlockState torch = block("minecraft:redstone_torch");
        torch.mStates.putString("torch_facing_direction", "west");
        fixture.set(shifted(1, 0, 0), torch);
        fixture.run(6);
        require(fixture.at(ORIGIN).mStates.getByte("triggered_bit", 0) == 0, "a torch powered the crafter it hangs on");

        fixture.set(shifted(-1, 0, 0), VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.run(6);
        require(fixture.at(ORIGIN).mStates.getByte("triggered_bit", 0) == 1, "a redstone block did not power a crafter");
    }

    // three rails meeting: the curve turns with the power and comes back
    void railJunctionSwitches() {
        RedstoneFixture fixture;
        const auto rail = [](int direction) { return withInt(*VanillaBlocks::fromIdentifier("minecraft:rail"),
                                                             "rail_direction", direction); };
        const auto direction = [&](const Vector3i &at) { return fixture.at(at).mStates.getInt("rail_direction", -1); };
        fixture.set(shifted(0, 0, -1), rail(0));
        fixture.set(shifted(0, 0, 1), rail(0));
        fixture.set(shifted(1, 0, 0), rail(1));
        fixture.set(ORIGIN, rail(6));
        fixture.run(6);
        require(direction(ORIGIN) == 6, "an unpowered junction did not keep to the south and east");

        const Vector3i power = shifted(-1, 0, 0);
        fixture.set(power, VanillaBlocks::REDSTONE_BLOCK().toBlockState());
        fixture.run(6);
        require(direction(ORIGIN) == 9, "a powered junction did not turn to the north and east");
        require(direction(shifted(1, 0, 0)) == 1 && direction(shifted(0, 0, 1)) == 0,
                "switching a junction turned the rails around it");

        fixture.set(power, BlockState(BlockNames::AIR));
        fixture.run(6);
        require(direction(ORIGIN) == 6, "the junction did not come back without power");
    }

    // a torch lit off by its own loop stays out until a neighbour changes
    void burntOutTorchTriesAgain() {
        RedstoneFixture fixture;
        fixture.set(ORIGIN, VanillaBlocks::STONE().toBlockState());
        fixture.set(shifted(1, 1, 0), VanillaBlocks::STONE().toBlockState());
        fixture.set(shifted(0, 1, 0), block("minecraft:redstone_wire"));
        BlockState torch = block("minecraft:redstone_torch");
        torch.mStates.putString("torch_facing_direction", "west");
        const Vector3i at = shifted(1, 0, 0);
        fixture.set(at, torch);
        fixture.run(120);

        const auto burnedOut = [&] {
            const BaseCircuitComponent *component = RedstoneSystem::circuitOf(fixture.mLevel).getComponent(at);
            require(component != nullptr && component->getInstanceType() == CircuitComponentType::Torch,
                    "the torch lost its circuit part");
            return static_cast<const RedstoneTorchCapacitor *>(component)->isBurnedOut();
        };
        require(burnedOut(), "a torch powering itself did not burn out");
        const BlockState state = fixture.at(at);
        VanillaBlocks::fromState(state)->onNeighbourChanged(fixture.mOwner, fixture.mLevel, at, state);
        require(!burnedOut(), "a burnt out torch did not try again when a neighbour changed");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        stateSignals();
        containerSignals();
        comparatorThroughBlock();
        comparatorReload();
        comparatorStateIsLevelScoped();
        sideInputsForgetWhatIsBroken();
        hopperLock();
        hopperPlacedPowered();
        openablePlacedPowered();
        circuitReload();
        circuitReloadAtBorder();
        tntGameRule();
        lightningRod();
        copperBulb();
        detectorRail();
        tripwireHookSounds();
        blockEntitySignals();
        platesFeelBoxes();
        dustPastHoppersAndPistons();
        idleTargetConducts();
        crafterIgnoresItsTorch();
        railJunctionSwitches();
        burntOutTorchTriesAgain();
        std::cout << "redstone checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
