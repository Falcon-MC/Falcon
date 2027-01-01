#include "Network/Handler/BlockActionHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/ItemDefinition.h"
#include "Protocol/Types/StartGameTypes.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/Actor/BlockActorStore.h"
#include "World/Level/Block/BaseRailBlock.h"
#include "World/Level/Block/Block.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/Circuit/CircuitSystem.h"
#include "World/Level/Block/PistonMovable.h"
#include "World/Level/Block/Systems/PistonSystem.h"
#include "World/Level/Block/Systems/RedstoneSystem.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <functional>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    const Vector3i ORIGIN(4, 64, 8);

    Vector3i east(const Vector3i &position, int steps) {
        return Vector3i(position.x + steps, position.y, position.z);
    }

    // a cleared slab of the spawn chunk, stone at y 63, ticked the way the server ticks a level
    struct Fixture {
        ServerNetworkHandler mOwner{"Circuit", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Fixture() {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            mLevel.setActiveColumns({BlockTickingQueue::column(0, 0)});
            mLevel.getChunk(0, 0);
            mLevel.getBlockActors().loadChunk(0, 0, {}, mOwner.getCodecContext());
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 72; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }
            run(4);
        }

        BlockState block(const char *identifier) {
            const Block *value = VanillaBlocks::fromIdentifier(identifier);
            require(value != nullptr, std::string("no block ") + identifier);
            return value->toBlockState();
        }

        void set(const Vector3i &position, const BlockState &state) {
            mLevel.setBlock(position, state, true);
        }

        BlockState at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z);
        }

        void step() {
            PistonSystem::tick(mOwner, mLevel);
            RedstoneSystem::tickCircuit(mOwner, mLevel);
            mLevel.tickBlockUpdates();
            RedstoneSystem::tick(mOwner, mLevel);
        }

        void run(int ticks) {
            for (int tick = 0; tick < ticks; ++tick)
                step();
        }

        // the tick a condition first held, counted from 1; 0 when it never did
        int within(int ticks, const std::function<bool()> &condition) {
            for (int tick = 1; tick <= ticks; ++tick) {
                step();
                if (condition())
                    return tick;
            }
            return 0;
        }

        int signal(const Vector3i &position) {
            return at(position).mStates.getInt("redstone_signal", 0);
        }

        BlockState lever(bool on) {
            BlockState state = block("minecraft:lever");
            state.mStates.putString("lever_direction", "up_north_south");
            state.mStates.putByte("open_bit", on ? 1 : 0);
            return state;
        }

        void flip(const Vector3i &position) {
            RedstoneSystem::onLeverActivated(mOwner, mLevel, position, at(position));
        }

        BlockState repeater(const char *facing, int delay) {
            BlockState state = block("minecraft:unpowered_repeater");
            state.mStates.putString("minecraft:cardinal_direction", facing);
            state.mStates.putInt("repeater_delay", delay);
            return state;
        }
    };

    // the game evaluates the circuit every second tick
    void evaluatesEverySecondTick() {
        CircuitSystem fresh;
        int count = 0;
        struct Loaded : public CircuitBlockSource {
            bool isLoaded(const Vector3i &) const override {
                return true;
            }
            bool isAir(const Vector3i &) const override {
                return true;
            }
            RedstoneConductivity getConductivity(const Vector3i &) const override {
                return {};
            }
        } region;
        for (int tick = 0; tick < 20; ++tick)
            count += fresh.tickRedstone(&region) ? 1 : 0;
        require(count == 10, "the circuit evaluated " + std::to_string(count) + " times in 20 ticks, not 10");
        require(fresh.tickRedstone(&region), "the first tick after an even count did not evaluate");
    }

    // dust loses one per block, and the whole line takes the signal in one evaluation
    void dustDampening() {
        Fixture fixture;
        const Vector3i source(0, ORIGIN.y, ORIGIN.z);
        fixture.set(source, fixture.lever(false));
        for (int step = 1; step <= 15; ++step)
            fixture.set(east(source, step), fixture.block("minecraft:redstone_wire"));
        fixture.run(6);

        fixture.flip(source);
        const int first = fixture.within(6, [&]() { return fixture.signal(east(source, 1)) != 0; });
        require(first != 0, "the first dust never got the signal");
        require(fixture.signal(east(source, 15)) == 1, "the fifteenth dust did not get the signal in the same tick");
        for (int step = 1; step <= 15; ++step) {
            const int expected = 16 - step;
            require(fixture.signal(east(source, step)) == expected,
                    "dust " + std::to_string(step) + " held " + std::to_string(fixture.signal(east(source, step)))
                            + ", not " + std::to_string(expected));
        }
    }

    // one evaluation per repeater step: delay 4 lags delay 1 by three evaluations, six ticks
    void repeaterDelay() {
        int ticks[4] = {};
        for (int delay = 0; delay < 4; ++delay) {
            Fixture fixture;
            const Vector3i source = ORIGIN;
            const Vector3i repeater = east(source, 1);
            fixture.set(source, fixture.block("minecraft:redstone_block"));
            fixture.set(source, BlockState(BlockNames::AIR));
            // cardinal_direction west: the repeater takes its input from the west, where the source is
            fixture.set(repeater, fixture.repeater("west", delay));
            fixture.set(east(source, 2), fixture.block("minecraft:redstone_wire"));
            fixture.run(6);
            fixture.set(source, fixture.block("minecraft:redstone_block"));
            ticks[delay] = fixture.within(20, [&]() { return fixture.at(repeater).mName == "minecraft:powered_repeater"; });
            require(ticks[delay] != 0, "a repeater with delay " + std::to_string(delay) + " never powered");
        }
        for (int delay = 1; delay < 4; ++delay)
            require(ticks[delay] - ticks[delay - 1] == 2,
                    "repeater delay step " + std::to_string(delay) + " took " +
                            std::to_string(ticks[delay] - ticks[delay - 1]) + " ticks, not one evaluation");
    }

    // a powered repeater feeding the side locks it: the block shows the lock while it lasts
    void repeaterLockState() {
        Fixture fixture;
        const Vector3i repeater = ORIGIN;
        const Vector3i side(repeater.x, repeater.y, repeater.z - 1);
        const Vector3i sideSource(repeater.x, repeater.y, repeater.z - 2);
        const auto locked = [&]() { return fixture.at(repeater).mStates.getByte("locked", 0) != 0; };
        fixture.set(repeater, fixture.repeater("west", 0));
        // cardinal_direction north: the side repeater takes its input from the north and feeds the main one
        fixture.set(side, fixture.repeater("north", 0));
        fixture.run(6);
        require(fixture.at(repeater).mStates.contains("locked") && !locked(), "an unfed repeater showed a lock");

        fixture.set(sideSource, fixture.block("minecraft:redstone_block"));
        require(fixture.within(10, locked) != 0, "a powered side repeater did not show the lock");
        require(fixture.at(side).mName == "minecraft:powered_repeater", "the side repeater did not power");

        fixture.set(sideSource, BlockState(BlockNames::AIR));
        require(fixture.within(10, [&]() { return !locked(); }) != 0,
                "the lock stayed after the side repeater went off");
    }

    // a torch turns off one evaluation after its block is powered, and back on one after
    void torchInverts() {
        Fixture fixture;
        const Vector3i block = ORIGIN;
        const Vector3i torch(block.x, block.y + 1, block.z);
        fixture.set(block, fixture.block("minecraft:stone"));
        BlockState lit = fixture.block("minecraft:redstone_torch");
        lit.mStates.putString("torch_facing_direction", "top");
        fixture.set(torch, lit);
        const Vector3i lever = east(block, 1);
        BlockState onWall = fixture.lever(false);
        onWall.mStates.putString("lever_direction", "east");
        fixture.set(lever, onWall);
        fixture.run(6);
        require(fixture.at(torch).mName == "minecraft:redstone_torch", "an unpowered torch was not lit");

        fixture.flip(lever);
        const int off = fixture.within(10, [&]() { return fixture.at(torch).mName == "minecraft:unlit_redstone_torch"; });
        require(off != 0 && off <= 4, "a torch on a powered block did not go out within two evaluations");
        fixture.flip(lever);
        const int on = fixture.within(10, [&]() { return fixture.at(torch).mName == "minecraft:redstone_torch"; });
        require(on != 0 && on <= 4, "a torch did not light again within two evaluations");
    }

    // wall torches on the four sides of a block, a block over each torch and dust on the block: the game links the
    // torches into a ring, and a torch taken out of the ring leaves no torch pointing at it
    void torchRing() {
        Fixture fixture;
        const Vector3i centre(8, 64, 8);
        fixture.set(centre, fixture.block("minecraft:stone"));
        // each torch hangs on the centre block: its facing names the side its support is on
        const Vector3i torches[4] = {Vector3i(8, 64, 7), Vector3i(7, 64, 8), Vector3i(8, 64, 9), Vector3i(9, 64, 8)};
        const char *facing[4] = {"south", "east", "north", "west"};
        for (int index = 0; index < 4; ++index) {
            const Vector3i &at = torches[index];
            fixture.set(Vector3i(at.x, at.y + 1, at.z), fixture.block("minecraft:stone"));
            BlockState torch = fixture.block("minecraft:redstone_torch");
            torch.mStates.putString("torch_facing_direction", facing[index]);
            fixture.set(at, torch);
        }
        fixture.set(Vector3i(centre.x, centre.y + 1, centre.z), fixture.block("minecraft:redstone_wire"));
        fixture.run(10);

        CircuitSystem &circuit = RedstoneSystem::circuitOf(fixture.mLevel);
        const auto torchAt = [&circuit](const Vector3i &at) {
            const BaseCircuitComponent *component = circuit.getComponent(at);
            require(component != nullptr && component->getInstanceType() == CircuitComponentType::Torch,
                    "a ring torch had no torch component");
            return static_cast<const RedstoneTorchCapacitor *>(component);
        };
        const RedstoneTorchCapacitor *first = torchAt(torches[0]);
        const RedstoneTorchCapacitor *next = first;
        for (int step = 0; step < 4; ++step) {
            require(next->getNextOrder() != nullptr, "a torch of the ring was not linked to the next one");
            next = next->getNextOrder();
        }
        require(next == first, "the four torches did not form one ring");
        require(torchAt(torches[0])->getNextOrder() == torchAt(torches[1]),
                "the light did not go from the north torch to the west one");

        const RedstoneTorchCapacitor *gone = torchAt(torches[1]);
        fixture.set(torches[1], BlockState(BlockNames::AIR));
        fixture.run(10);
        for (int index = 0; index < 4; ++index) {
            if (index == 1)
                continue;
            const RedstoneTorchCapacitor *torch = torchAt(torches[index]);
            for (int step = 0; step < 4 && torch != nullptr; ++step) {
                require(torch != gone, "a torch still pointed at a torch taken out of the ring");
                torch = torch->getNextOrder();
            }
        }
        // the rebuilt ring goes north, south, east and back to north
        require(torchAt(torches[0])->getNextOrder() == torchAt(torches[2])
                        && torchAt(torches[2])->getNextOrder() == torchAt(torches[3])
                        && torchAt(torches[3])->getNextOrder() == torchAt(torches[0]),
                "the three torches left did not form one ring in order");
    }

    // the ring's block powered from outside the ring: the game lights every torch of the ring
    void torchRingOutsidePower() {
        Fixture fixture;
        const Vector3i centre(8, 64, 8);
        fixture.set(centre, fixture.block("minecraft:stone"));
        const Vector3i torches[4] = {Vector3i(8, 64, 7), Vector3i(7, 64, 8), Vector3i(8, 64, 9), Vector3i(9, 64, 8)};
        const char *facing[4] = {"south", "east", "north", "west"};
        for (int index = 0; index < 4; ++index) {
            const Vector3i &at = torches[index];
            fixture.set(Vector3i(at.x, at.y + 1, at.z), fixture.block("minecraft:stone"));
            BlockState torch = fixture.block("minecraft:redstone_torch");
            torch.mStates.putString("torch_facing_direction", facing[index]);
            fixture.set(at, torch);
        }
        fixture.set(Vector3i(centre.x, centre.y + 1, centre.z), fixture.block("minecraft:redstone_wire"));
        // a lever hanging under the centre block strongly powers it
        BlockState lever = fixture.lever(true);
        lever.mStates.putString("lever_direction", "down_east_west");
        fixture.set(Vector3i(centre.x, centre.y - 1, centre.z), lever);
        fixture.run(12);
        for (int tick = 0; tick < 6; ++tick) {
            fixture.run(1);
            for (const Vector3i &at: torches)
                require(fixture.at(at).mName == "minecraft:redstone_torch",
                        "a ring torch was off while the ring's block was powered from outside");
        }

        fixture.flip(Vector3i(centre.x, centre.y - 1, centre.z));
        fixture.run(10);
        unsigned litTorches = 0;
        for (int tick = 0; tick < 12; ++tick) {
            fixture.run(1);
            unsigned litThisTick = 0;
            for (unsigned index = 0; index < 4; ++index) {
                if (fixture.at(torches[index]).mName == "minecraft:redstone_torch")
                    litThisTick |= 1u << index;
            }
            if (litThisTick != 0 && (litThisTick & (litThisTick - 1)) == 0)
                litTorches |= litThisTick;
        }
        require(litTorches == 15, "the light did not go around the ring again after outside power fell");
    }

    // the lamp lights with the evaluation and goes out four ticks after it loses power
    void lampTurnsOffLate() {
        Fixture fixture;
        const Vector3i lever = ORIGIN;
        const Vector3i lamp = east(lever, 1);
        fixture.set(lever, fixture.lever(false));
        fixture.set(lamp, fixture.block("minecraft:redstone_lamp"));
        fixture.run(6);

        fixture.flip(lever);
        const int on = fixture.within(6, [&]() { return fixture.at(lamp).mName == "minecraft:lit_redstone_lamp"; });
        require(on != 0 && on <= 2, "a lamp beside a lever did not light within an evaluation");
        fixture.flip(lever);
        const int off = fixture.within(12, [&]() { return fixture.at(lamp).mName == "minecraft:redstone_lamp"; });
        require(off >= 5 && off <= 6, "a lamp went out " + std::to_string(off) + " ticks after losing power, not 4 after the evaluation");
    }

    // a lamp lit from the next chunk stays lit while that chunk is unloaded, and through its reload
    void chunkBorder() {
        Fixture fixture;
        fixture.mLevel.getChunk(1, 0);
        fixture.mLevel.setActiveColumns({BlockTickingQueue::column(0, 0), BlockTickingQueue::column(1, 0)});
        const Vector3i lamp(15, 64, 8);
        const Vector3i power(16, 64, 8);
        fixture.set(lamp, fixture.block("minecraft:redstone_lamp"));
        fixture.set(power, fixture.block("minecraft:redstone_block"));
        fixture.run(6);
        require(fixture.at(lamp).mName == "minecraft:lit_redstone_lamp", "a lamp beside a redstone block was not lit");

        LevelChunk east = fixture.mLevel.extractChunk(1, 0);
        fixture.run(12);
        require(fixture.at(lamp).mName == "minecraft:lit_redstone_lamp",
                "a lamp lit from an unloaded chunk went out");
        fixture.mLevel.insertChunk(std::move(east));
        fixture.run(12);
        require(fixture.at(lamp).mName == "minecraft:lit_redstone_lamp",
                "a lamp lit from the next chunk went out after that chunk loaded again");
    }

    // a powered piston blocked by obsidian extends once the obsidian is gone, with no change of power
    void pistonRetry() {
        Fixture fixture;
        const Vector3i piston = ORIGIN;
        BlockState state = fixture.block("minecraft:piston");
        state.mStates.putInt("facing_direction", 1);
        fixture.set(piston, state);
        const Vector3i front(piston.x, piston.y + 1, piston.z);
        fixture.set(front, fixture.block("minecraft:obsidian"));
        fixture.set(Vector3i(piston.x + 1, piston.y, piston.z), fixture.block("minecraft:redstone_block"));
        fixture.run(10);
        require(!PistonSystem::isExtended(fixture.mLevel, piston, fixture.at(piston)),
                "a piston pushed obsidian");
        fixture.set(front, BlockState(BlockNames::AIR));
        fixture.run(10);
        require(PistonSystem::isExtended(fixture.mLevel, piston, fixture.at(piston)),
                "a powered piston did not extend once the obsidian in front was gone");
    }

    // a cell with no component, such as the air an armor stand stands in, takes the power its neighbours give it
    // from their side: a lever powers it, a repeater running past it does not
    void powerAtAirCell() {
        Fixture fixture;
        const Vector3i cell = ORIGIN;
        BlockState lever = fixture.lever(true);
        fixture.set(Vector3i(cell.x - 1, cell.y, cell.z), lever);
        fixture.run(6);
        require(RedstoneSystem::isBlockIndirectlyGettingPowered(fixture.mOwner, fixture.mLevel, cell) == 15,
                "an air cell beside a lever got no power");

        Fixture other;
        // a repeater east of the cell, running north to south: the cell is beside it, not in front
        const Vector3i repeater = east(cell, 1);
        other.set(Vector3i(repeater.x, repeater.y, repeater.z - 1), other.block("minecraft:redstone_block"));
        other.set(repeater, other.repeater("north", 0));
        other.run(6);
        require(other.at(repeater).mName == "minecraft:powered_repeater", "the repeater beside the cell was not powered");
        const int fromRepeater = RedstoneSystem::getRedstonePower(other.mOwner, other.mLevel, repeater, RedstoneFace::EAST);
        require(fromRepeater == 0, "a repeater beside a cell powered it");
    }

    // the game's own conductivity table: full blocks it lists conduct, glowstone conducts but stops wire stepping
    // down, a hopper neither, a top slab only stops the step down
    void conductivity() {
        const auto of = [](const char *name) { return RedstoneConductivity::of(BlockState(name)); };
        require(of("minecraft:stone").mConductor && of("minecraft:cobblestone").mConductor
                        && of("minecraft:white_wool").mConductor && of("minecraft:redstone_lamp").mConductor,
                "a listed full block did not conduct");
        require(!of("minecraft:glass").mConductor && of("minecraft:glass").mAllowsWireToStepDown,
                "glass conducted or stopped wire stepping down");
        require(of("minecraft:glowstone").mConductor && !of("minecraft:glowstone").mAllowsWireToStepDown,
                "glowstone did not conduct and stop the step down");
        require(!of("minecraft:hopper").mConductor && !of("minecraft:hopper").mAllowsWireToStepDown,
                "a hopper conducted or let wire step down");
        BlockState slab("minecraft:smooth_stone_slab");
        slab.mStates.putString("minecraft:vertical_half", "top");
        require(!RedstoneConductivity::of(slab).mConductor && !RedstoneConductivity::of(slab).mAllowsWireToStepDown,
                "a top slab conducted or let wire step down");
        require(of("minecraft:white_concrete_double_slab").mConductor && !of("minecraft:white_concrete_slab").mConductor,
                "the data-driven concrete slabs lost their conductivity");
    }

    // a lever strongly powers the block it hangs on; the lamp beyond hears it only through a conductor
    void strongPowerThroughConductors() {
        for (const char *support: {"minecraft:cobblestone", "minecraft:glass"}) {
            Fixture fixture;
            const Vector3i block = ORIGIN;
            fixture.set(block, fixture.block(support));
            BlockState lever = fixture.lever(true);
            lever.mStates.putString("lever_direction", "west");
            fixture.set(east(block, -1), lever);
            fixture.set(east(block, 1), fixture.block("minecraft:redstone_lamp"));
            fixture.run(8);
            const bool lit = fixture.at(east(block, 1)).mName == "minecraft:lit_redstone_lamp";
            require(lit == (std::string(support) == "minecraft:cobblestone"),
                    std::string("a lamp behind ") + support + (lit ? " lit" : " stayed dark"));
        }
    }

    // the game's producer setups: a lever or button stops dust stepping down past it, a plate does not; the lever
    // and the plate strongly power the block they sit on
    void producerSetups() {
        Fixture fixture;
        const Vector3i lever = ORIGIN;
        const Vector3i plate = east(ORIGIN, 2);
        const Vector3i button = east(ORIGIN, 4);
        BlockState leverState = fixture.lever(false);
        leverState.mStates.putString("lever_direction", "up_east_west");
        fixture.set(lever, leverState);
        fixture.set(plate, fixture.block("minecraft:stone_pressure_plate"));
        BlockState buttonState = fixture.block("minecraft:stone_button");
        buttonState.mStates.putInt("facing_direction", 1);
        fixture.set(button, buttonState);
        fixture.run(4);
        CircuitSystem &circuit = RedstoneSystem::circuitOf(fixture.mLevel);
        const BaseCircuitComponent *leverComponent = circuit.getComponent(lever);
        const BaseCircuitComponent *plateComponent = circuit.getComponent(plate);
        const BaseCircuitComponent *buttonComponent = circuit.getComponent(button);
        require(leverComponent != nullptr && plateComponent != nullptr && buttonComponent != nullptr,
                "a lever, plate or button had no circuit component");
        require(leverComponent->blocksWireStepDown() && buttonComponent->blocksWireStepDown(),
                "a lever or button let dust step down past it");
        require(!plateComponent->blocksWireStepDown(), "a pressure plate stopped dust stepping down past it");
        require(leverComponent->getDirection() == CircuitFace::DOWN && plateComponent->getDirection() == CircuitFace::DOWN
                        && buttonComponent->getDirection() == CircuitFace::DOWN,
                "a lever, plate or button on the floor did not strongly power the block under it");
    }

    // the game's consumer setups: only the trapdoor skips its first update, trapdoors and fence gates stop dust
    // stepping down past them, and a torch hung on a lamp does not light it
    void consumerSetups() {
        Fixture fixture;
        const Vector3i trapdoor = ORIGIN;
        const Vector3i gate = east(ORIGIN, 2);
        const Vector3i door = east(ORIGIN, 4);
        const Vector3i note = east(ORIGIN, 6);
        fixture.set(trapdoor, fixture.block("minecraft:trapdoor"));
        fixture.set(gate, fixture.block("minecraft:fence_gate"));
        BlockState upper = fixture.block("minecraft:wooden_door");
        upper.mStates.putByte("upper_block_bit", 1);
        // both halves at once, without the neighbour checks that would break a lone half
        fixture.mLevel.setBlock(door, fixture.block("minecraft:wooden_door"), false);
        fixture.mLevel.setBlock(Vector3i(door.x, door.y + 1, door.z), upper, false);
        fixture.set(note, fixture.block("minecraft:noteblock"));
        fixture.run(4);
        CircuitSystem &circuit = RedstoneSystem::circuitOf(fixture.mLevel);
        const auto component = [&circuit, &fixture](const Vector3i &at) {
            const BaseCircuitComponent *found = circuit.getComponent(at);
            require(found != nullptr, "a " + fixture.at(at).mName + " had no circuit component");
            return found;
        };
        require(component(trapdoor)->ignoresFirstUpdate(), "a trapdoor took its first update");
        require(!component(gate)->ignoresFirstUpdate() && !component(door)->ignoresFirstUpdate()
                        && !component(note)->ignoresFirstUpdate(),
                "a fence gate, door or note block was marked to skip its first update");
        require(component(trapdoor)->blocksWireStepDown() && component(gate)->blocksWireStepDown(),
                "a trapdoor or fence gate let dust step down past it");
        require(!component(door)->blocksWireStepDown() && !component(note)->blocksWireStepDown(),
                "a door or note block stopped dust stepping down past it");

        const Vector3i lamp(8, 64, 12);
        fixture.set(lamp, fixture.block("minecraft:redstone_lamp"));
        BlockState torch = fixture.block("minecraft:redstone_torch");
        // hung on the lamp's east side: its support is west of it
        torch.mStates.putString("torch_facing_direction", "west");
        fixture.set(east(lamp, 1), torch);
        fixture.run(10);
        require(fixture.at(east(lamp, 1)).mName == "minecraft:redstone_torch", "the torch on the lamp was not lit");
        require(fixture.at(lamp).mName == "minecraft:redstone_lamp", "a torch hung on a lamp lit it");
    }

    // a lamp passes power on: a lever on top of it strongly powers it, and the dust beside it takes the signal
    void lampPassesPowerOn() {
        Fixture fixture;
        const Vector3i lamp = ORIGIN;
        fixture.set(lamp, fixture.block("minecraft:redstone_lamp"));
        BlockState lever = fixture.lever(true);
        lever.mStates.putString("lever_direction", "up_east_west");
        fixture.set(Vector3i(lamp.x, lamp.y + 1, lamp.z), lever);
        fixture.set(east(lamp, 1), fixture.block("minecraft:redstone_wire"));
        fixture.run(8);
        require(fixture.at(lamp).mName == "minecraft:lit_redstone_lamp", "a lamp under a lever was not lit");
        require(fixture.signal(east(lamp, 1)) == 15, "dust beside a lamp powered by a lever on it got no signal");
    }

    // a powered rail beside a redstone block passes the power along eight more rails of its kind and axis
    void railLine() {
        Fixture fixture;
        const Vector3i source(0, ORIGIN.y, ORIGIN.z);
        BlockState rail = fixture.block("minecraft:golden_rail");
        rail.mStates.putInt("rail_direction", 1);
        for (int step = 1; step <= 10; ++step)
            fixture.set(east(source, step), rail);
        // a rail across the line: on the other axis, it stays off
        BlockState across = rail;
        across.mStates.putInt("rail_direction", 0);
        fixture.set(Vector3i(source.x + 1, source.y, source.z + 1), across);
        fixture.run(6);
        const auto powered = [&fixture](const Vector3i &at) {
            return fixture.at(at).mStates.getByte("rail_data_bit", 0) != 0;
        };
        require(!powered(east(source, 1)), "a rail with no power around it was powered");

        fixture.set(source, fixture.block("minecraft:redstone_block"));
        fixture.run(6);
        for (int step = 1; step <= 9; ++step)
            require(powered(east(source, step)), "rail " + std::to_string(step) + " of the line was not powered");
        require(!powered(east(source, 10)), "the tenth rail, nine past the source, was powered");
        require(!powered(Vector3i(source.x + 1, source.y, source.z + 1)), "a rail on the other axis was powered");

        // a rail's strength is how far the power still reaches, not a signal: it gives no redstone power
        require(RedstoneSystem::getWeakPower(fixture.mOwner, fixture.mLevel, east(source, 1), RedstoneFace::UP) == 0
                        && RedstoneSystem::isBlockIndirectlyGettingPowered(
                                   fixture.mOwner, fixture.mLevel, Vector3i(source.x + 1, source.y + 1, source.z)) == 0,
                "a powered rail gave redstone power");

        fixture.set(source, BlockState(BlockNames::AIR));
        fixture.run(6);
        for (int step = 1; step <= 9; ++step)
            require(!powered(east(source, step)), "rail " + std::to_string(step) + " stayed powered without a source");
    }

    void railSlopeConnection() {
        Fixture fixture;
        const Vector3i lower = ORIGIN;
        const Vector3i upper(lower.x + 1, lower.y + 1, lower.z);
        BlockState flat = fixture.block("minecraft:golden_rail");
        flat.mStates.putInt("rail_direction", BaseRailBlock::STRAIGHT_EAST_WEST);
        fixture.set(Vector3i(upper.x, upper.y - 1, upper.z), fixture.block("minecraft:stone"));
        fixture.set(lower, flat);
        fixture.set(upper, flat);
        fixture.set(east(lower, -1), fixture.block("minecraft:redstone_block"));
        fixture.run(8);
        require(fixture.at(lower).mStates.getByte("rail_data_bit", 0) != 0, "the lower rail had no input");
        // the game tries the rails one up and one down on every side, whatever the slope
        require(fixture.at(upper).mStates.getByte("rail_data_bit", 0) != 0,
                "two flat rails at different heights did not share power");

        BlockState slope = flat;
        slope.mStates.putInt("rail_direction", BaseRailBlock::ASCENDING_EAST);
        fixture.set(lower, slope);
        fixture.run(8);
        require(fixture.at(upper).mStates.getByte("rail_data_bit", 0) != 0,
                "the upper rail did not get power from the slope connected to it");
    }

    // the game's movable table: what a piston pushes, pulls, breaks or stops at
    void pistonMovableTable() {
        const auto movement = [](const char *name) { return PistonMovable::of(name).mMovement; };
        require(movement("minecraft:obsidian") == PistonMovement::Immovable
                        && movement("minecraft:jukebox") == PistonMovement::Immovable
                        && movement("minecraft:enchanting_table") == PistonMovement::Immovable
                        && movement("minecraft:grindstone") == PistonMovement::Immovable,
                "a block the game never moves was movable");
        require(movement("minecraft:oak_leaves") == PistonMovement::Popped
                        && movement("minecraft:white_shulker_box") == PistonMovement::Popped
                        && movement("minecraft:campfire") == PistonMovement::Popped
                        && movement("minecraft:moss_block") == PistonMovement::Popped
                        && movement("minecraft:lava") == PistonMovement::Popped,
                "a block the game breaks on a push was moved");
        require(movement("minecraft:white_glazed_terracotta") == PistonMovement::Push
                        && movement("minecraft:heavy_core") == PistonMovement::Push,
                "a push-only block could be pulled");
        require(movement("minecraft:chest") == PistonMovement::PushPull
                        && movement("minecraft:stone") == PistonMovement::PushPull
                        && movement("minecraft:white_carpet") == PistonMovement::PushPull,
                "a block without a movable component did not push and pull");
        require(PistonMovable::of("minecraft:slime").mSticky && PistonMovable::of("minecraft:honey_block").mSticky
                        && !PistonMovable::of("minecraft:stone").mSticky,
                "the sticky blocks were wrong");
    }

    // a piston facing east at x 1, powered from behind by a redstone block at x 0
    struct PistonLine {
        Fixture mFixture;
        Vector3i mPiston = Vector3i(1, ORIGIN.y, ORIGIN.z);

        explicit PistonLine(bool sticky) {
            BlockState piston = mFixture.block(sticky ? "minecraft:sticky_piston" : "minecraft:piston");
            // the stored facing is reversed on the horizontal axes: west stored faces east
            piston.mStates.putInt("facing_direction", 4);
            mFixture.set(mPiston, piston);
        }

        void power(bool on) {
            mFixture.set(Vector3i(0, mPiston.y, mPiston.z),
                         on ? mFixture.block("minecraft:redstone_block") : BlockState(BlockNames::AIR));
            mFixture.run(12);
        }

        bool extended() {
            return PistonSystem::isExtended(mFixture.mLevel, mPiston, mFixture.at(mPiston));
        }
    };

    void pistonMoves() {
        {
            PistonLine line(false);
            line.mFixture.set(east(line.mPiston, 1), line.mFixture.block("minecraft:jukebox"));
            line.power(true);
            require(!line.extended() && line.mFixture.at(east(line.mPiston, 1)).mName == "minecraft:jukebox",
                    "a piston pushed a jukebox");
        }
        {
            PistonLine line(false);
            line.mFixture.set(east(line.mPiston, 1), line.mFixture.block("minecraft:white_shulker_box"));
            line.power(true);
            require(line.extended() && line.mFixture.at(east(line.mPiston, 2)).mName == "minecraft:air",
                    "a pushed shulker box was not broken");
        }
        {
            PistonLine line(true);
            line.mFixture.set(east(line.mPiston, 1), line.mFixture.block("minecraft:white_glazed_terracotta"));
            line.power(true);
            require(line.extended() && line.mFixture.at(east(line.mPiston, 2)).mName == "minecraft:white_glazed_terracotta",
                    "a sticky piston did not push glazed terracotta");
            line.power(false);
            require(!line.extended() && line.mFixture.at(east(line.mPiston, 2)).mName == "minecraft:white_glazed_terracotta",
                    "a sticky piston pulled glazed terracotta");
        }
        {
            // an extended piston holds: the piston behind it cannot push it
            PistonLine line(false);
            const Vector3i front = east(line.mPiston, 2);
            BlockState second = line.mFixture.block("minecraft:piston");
            second.mStates.putInt("facing_direction", 1);
            line.mFixture.set(front, second);
            line.mFixture.set(Vector3i(front.x, front.y, front.z + 1), line.mFixture.block("minecraft:redstone_block"));
            line.mFixture.run(12);
            require(PistonSystem::isExtended(line.mFixture.mLevel, front, line.mFixture.at(front)),
                    "the second piston did not extend");
            line.mFixture.set(east(line.mPiston, 1), line.mFixture.block("minecraft:stone"));
            line.power(true);
            require(!line.extended(), "a piston pushed an extended piston");
        }
    }

    // the arm is out at once and the block lands two ticks later
    void pistonTakesTwoTicks() {
        PistonLine line(true);
        const Vector3i stone = east(line.mPiston, 1);
        const Vector3i pushed = east(line.mPiston, 2);
        line.mFixture.set(stone, line.mFixture.block("minecraft:stone"));
        line.mFixture.set(Vector3i(0, line.mPiston.y, line.mPiston.z), line.mFixture.block("minecraft:redstone_block"));
        const auto isStone = [&](const Vector3i &at) { return line.mFixture.at(at).mName == "minecraft:stone"; };
        require(line.mFixture.within(10, [&] { return line.extended(); }) > 0, "a powered piston did not extend");
        require(line.mFixture.within(6, [&] { return isStone(pushed); }) == 2, "a push did not take two ticks");

        line.mFixture.set(Vector3i(0, line.mPiston.y, line.mPiston.z), BlockState(BlockNames::AIR));
        require(line.mFixture.within(10, [&] { return !line.extended(); }) > 0, "a piston without power stayed out");
        require(line.mFixture.within(6, [&] { return isStone(stone); }) == 2, "a pull did not take two ticks");
    }

    // two pistons face each other around a block with one free cell: the first to move takes it
    void pistonsShareACell() {
        PistonLine line(false);
        const Vector3i cell = east(line.mPiston, 2);
        const Vector3i other = east(line.mPiston, 3);
        line.mFixture.set(east(line.mPiston, 1), line.mFixture.block("minecraft:stone"));
        BlockState facing = line.mFixture.block("minecraft:piston");
        facing.mStates.putInt("facing_direction", 5);
        line.mFixture.set(other, facing);
        line.mFixture.set(east(other, 1), line.mFixture.block("minecraft:redstone_block"));
        line.power(true);
        const bool first = line.extended();
        const bool second = PistonSystem::isExtended(line.mFixture.mLevel, other, line.mFixture.at(other));
        require(first != second, "two pistons put their arm and a block in the same cell");
        require(line.mFixture.at(first ? cell : east(line.mPiston, 1)).mName == "minecraft:stone",
                "the block between two pistons was lost");
    }

    size_t droppedPistons(ServerNetworkHandler &owner) {
        size_t count = 0;
        for (const std::unique_ptr<ItemActor> &dropped: owner.getItemEntities())
            count += !dropped->isRemoved() && !dropped->getItem().isAir()
                     && dropped->getItem().mDefinition->getIdentifier() == "minecraft:piston";
        return count;
    }

    // the arm and its piston break together; the piston drops, except for a player in creative
    void brokenArmTakesItsPiston() {
        for (const bool creative: {false, true}) {
            PistonLine line(false);
            line.power(true);
            ServerNetworkHandler &owner = line.mFixture.mOwner;
            Level &level = line.mFixture.mLevel;
            const Vector3i arm = east(line.mPiston, 1);
            const BlockState state = line.mFixture.at(arm);
            require(PistonSystem::isArmCollision(state.mName), "the piston has no arm");
            ServerPlayer player(NetworkIdentifier(), 9201);
            player.setGameType((int32_t) (creative ? GameType::Creative : GameType::Survival));
            VanillaBlocks::fromState(state)->onPlayerWillDestroy(owner, player, level, arm, state);
            BlockActionHandler::destroyBlock(owner, level, arm, state, !creative, ItemStack::air());
            require(line.mFixture.at(arm).mName == BlockNames::AIR
                            && line.mFixture.at(line.mPiston).mName == BlockNames::AIR,
                    "a piston stayed after its arm was broken");
            require(droppedPistons(owner) == (creative ? 0u : 1u),
                    "a broken arm did not drop its piston once, or dropped it in creative");
        }
    }

    // no quasi-connectivity: power above and beside a piston's top does nothing
    void pistonNoQuasiConnectivity() {
        Fixture fixture;
        const Vector3i piston = ORIGIN;
        BlockState state = fixture.block("minecraft:piston");
        state.mStates.putInt("facing_direction", 1);
        fixture.set(piston, state);
        fixture.set(Vector3i(piston.x + 1, piston.y + 1, piston.z), fixture.block("minecraft:redstone_block"));
        fixture.run(10);
        require(!PistonSystem::isExtended(fixture.mLevel, piston, fixture.at(piston)),
                "a piston powered diagonally above extended");
        fixture.set(Vector3i(piston.x + 1, piston.y, piston.z), fixture.block("minecraft:redstone_block"));
        fixture.run(10);
        require(PistonSystem::isExtended(fixture.mLevel, piston, fixture.at(piston)),
                "a piston beside a redstone block did not extend");
    }
}

int main() {
    try {
        evaluatesEverySecondTick();
        dustDampening();
        repeaterDelay();
        repeaterLockState();
        torchInverts();
        torchRing();
        torchRingOutsidePower();
        lampTurnsOffLate();
        pistonNoQuasiConnectivity();
        chunkBorder();
        pistonRetry();
        powerAtAirCell();
        conductivity();
        strongPowerThroughConductors();
        producerSetups();
        consumerSetups();
        lampPassesPowerOn();
        railLine();
        railSlopeConnection();
        pistonMovableTable();
        pistonMoves();
        pistonTakesTwoTicks();
        pistonsShareACell();
        brokenArmTakesItsPiston();
        std::cout << "circuit checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
