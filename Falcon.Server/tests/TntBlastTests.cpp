#include "Core/Debug/BedrockLog.h"
#include "Core/Debug/ContentLogEndPoint.h"
#include "Core/Event/Event.h"
#include "Network/Handler/BlockActionHandler.h"
#include "Network/Handler/ItemActorHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/LevelEventPacket.h"
#include "Server/PropertiesSettings.h"
#include "World/Actor/Misc/ItemActor.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/ServerActor.h"
#include "World/Level/Block/BlockData.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/TntBlock.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
    const float FLOOR = 64.0f;
    const double SIZE = 4.0;

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // what one explosion adds to the motion of a tnt, from the per ray reading of the blocks
    Vector3f expectedPush(Level &level, const Vector3f &source, const Vector3f &position) {
        const float half = PrimedTntActor::SIZE * 0.5f;
        const AxisAlignedBB box(position.x - half, position.y, position.z - half, position.x + half,
                                position.y + PrimedTntActor::SIZE, position.z + half);
        // measured from the middle of the source to the bottom of the target, less half its width
        const Vector3f measured(source.x,
                                source.y + (PrimedTntActor::BASE_OFFSET - (float) PrimedTntActor::EXPLOSION_Y_OFFSET),
                                source.z);
        const double x = (double) position.x - (double) measured.x;
        const double y = (double) position.y - (double) measured.y;
        const double z = (double) position.z - (double) measured.z;
        const double distance = std::max(0.0, std::sqrt(x * x + y * y + z * z) - (double) PrimedTntActor::SIZE * 0.5)
                                / (SIZE * 2.0);
        if (distance > 1.0)
            return Vector3f();

        // pushed from the point it goes off at, towards the middle of the target
        const Vector3f offset(position.x - source.x, position.y + PrimedTntActor::BASE_OFFSET - source.y,
                              position.z - source.z);
        const float length = std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        const double impact = (1.0 - distance) * Explosion::getBlockDensity(level, source, box);
        return Vector3f(offset.x / length * (float) impact, offset.y / length * (float) impact,
                        offset.z / length * (float) impact);
    }

    // every kind of ground takes the blast resistance of the game, stone as much as cobblestone
    void blastResistances() {
        const std::pair<const char *, float> expected[] = {
                {"minecraft:stone", 6.0f},      {"minecraft:cobblestone", 6.0f}, {"minecraft:deepslate", 6.0f},
                {"minecraft:dirt", 0.5f},       {"minecraft:sand", 0.5f},        {"minecraft:grass_block", 0.6f},
                {"minecraft:oak_planks", 3.0f}, {"minecraft:oak_log", 2.0f},     {"minecraft:packed_ice", 0.5f},
                {"minecraft:water", 100.0f},    {"minecraft:obsidian", 1200.0f}};
        for (const auto &[name, resistance]: expected) {
            const BlockData *data = BlockDataTable::find(name);
            require(data != nullptr && data->mResistance == resistance,
                    std::string(name) + " does not resist explosions as in the game");
        }
    }

    // a ray loses 1.89 to stone every 0.3 and starts with 3.9 at most: it dies in the block it starts from
    void creeperCrater() {
        ServerNetworkHandler owner("Creeper crater", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const Vector3i middle(8, 100, 8);
        for (int32_t x = 2; x <= 14; x++) {
            for (int32_t y = 94; y <= 106; y++) {
                for (int32_t z = 2; z <= 14; z++)
                    level.setBlockState(x, y, z, BlockState("minecraft:stone"));
            }
        }
        Explosion explosion(owner, level, Vector3f(8.5f, 100.5f, 8.5f), 3.0, nullptr, false);
        require(explosion.explode(), "the creeper explosion did not run");
        require(level.getBlockState(middle.x, middle.y, middle.z).mName == "minecraft:air", "the crater is empty");
        for (int32_t x = 2; x <= 14; x++) {
            for (int32_t y = 94; y <= 106; y++) {
                for (int32_t z = 2; z <= 14; z++) {
                    const bool source = x == middle.x && y == middle.y && z == middle.z;
                    require(source || level.getBlockState(x, y, z).mName == "minecraft:stone",
                            "a creeper dug too far into stone");
                }
            }
        }
    }

    void run() {
        ServerNetworkHandler owner("Tnt blast", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        for (int32_t x = -2; x <= 2; x++) {
            for (int32_t z = -2; z <= 2; z++)
                level.insertChunk(LevelChunk(x, z)).setPopulated(true);
        }

        // a floor, a wall and a slab: targets in the open, hidden and half hidden
        for (int32_t x = -12; x <= 12; x++) {
            for (int32_t z = -12; z <= 12; z++)
                level.setBlockState(x, (int32_t) FLOOR - 1, z, BlockState("minecraft:obsidian"));
        }
        for (int32_t y = 0; y < 3; y++) {
            for (int32_t z = -1; z <= 1; z++)
                level.setBlockState(3, (int32_t) FLOOR + y, z, BlockState("minecraft:obsidian"));
        }
        level.setBlockState(-3, (int32_t) FLOOR, 0, BlockState("minecraft:smooth_stone_slab"));

        // a summoned tnt is the primed one, and nothing pushes it around
        ServerActor *summoned = owner.spawnActor(level, "minecraft:tnt", Vector3f(0.5f, FLOOR, 0.5f));
        require(dynamic_cast<PrimedTntActor *>(summoned) != nullptr, "a summoned tnt is not primed");
        require(!summoned->isPushable(), "a primed tnt is pushable");
        require(summoned->getSize().mWidth == PrimedTntActor::SIZE && summoned->getSize().mHeight == PrimedTntActor::SIZE,
                "a primed tnt is not its 0.98 box");

        std::vector<Vector3f> spots = {
                Vector3f(1.5f, FLOOR, 0.5f),   Vector3f(5.5f, FLOOR, 0.5f),  Vector3f(4.6f, FLOOR + 2.4f, 0.2f),
                Vector3f(-4.5f, FLOOR, 0.5f),  Vector3f(0.5f, FLOOR, 6.5f),  Vector3f(2.5f, FLOOR + 3.0f, -2.5f),
                Vector3f(-6.2f, FLOOR, -3.7f), Vector3f(0.5f, FLOOR, 9.5f),  Vector3f(0.5f, FLOOR + 5.0f, 0.5f),
                Vector3f(5.5f, FLOOR, 1.6f),   Vector3f(-3.5f, FLOOR + 0.6f, 0.5f)};
        // and a lattice all around, steps and pillars in the way: every kind of half hidden target
        for (int32_t x = -5; x <= 5; x += 2) {
            for (int32_t z = -5; z <= 5; z += 2) {
                level.setBlockState(x * 2, (int32_t) FLOOR + ((x + z) & 3), z, BlockState("minecraft:obsidian"));
                for (int32_t y = 0; y <= 4; y += 2)
                    spots.push_back(Vector3f((float) x + 0.37f, FLOOR + (float) y + 0.21f * (float) ((x + 5) % 3),
                                             (float) z + 0.63f));
            }
        }
        std::vector<ServerActor *> targets;
        for (const Vector3f &spot: spots)
            targets.push_back(owner.spawnPrimedTnt(level, spot, Vector3f(), 1000));

        const Vector3f source(0.5f, FLOOR + 0.06125f, 0.5f);
        std::vector<Vector3f> expected;
        bool hidden = false;
        bool open = false;
        for (const Vector3f &spot: spots) {
            expected.push_back(expectedPush(level, source, spot));
            const Vector3f &push = expected.back();
            if (push.x == 0.0f && push.y == 0.0f && push.z == 0.0f)
                hidden = true;
            else
                open = true;
        }
        require(hidden && open, "the scene needs a hidden target and an open one");

        // two explosions sharing one batch, as at the end of a tick
        ExplosionBatch batch(owner);
        for (int round = 0; round < 2; round++) {
            Explosion explosion(owner, level, source, SIZE, summoned, true);
            explosion.setBatch(&batch);
            require(explosion.explodeWithoutBlocks(), "the explosion did not run");
        }

        for (size_t index = 0; index < targets.size(); index++) {
            const Vector3f motion = targets[index]->getMotion();
            const Vector3f once = expected[index];
            const Vector3f twice(once.x + once.x, once.y + once.y, once.z + once.z);
            require(motion.x == twice.x && motion.y == twice.y && motion.z == twice.z,
                    "target " + std::to_string(index) + " was pushed " + std::to_string(motion.x) + " "
                            + std::to_string(motion.y) + " " + std::to_string(motion.z) + ", expected "
                            + std::to_string(twice.x) + " " + std::to_string(twice.y) + " "
                            + std::to_string(twice.z));
        }
        require(summoned->getMotion().x == 0.0f && summoned->getMotion().z == 0.0f, "the source pushed itself");

        // the blocks broken are the same with or without the field: obsidian holds, a dirt pile does not
        for (int32_t x = -1; x <= 1; x++) {
            for (int32_t z = -1; z <= 1; z++)
                level.setBlockState(x, (int32_t) FLOOR + 1, z + 4, BlockState("minecraft:dirt"));
        }
        // the explosion has its own effects: a player near it is not sent those of each block
        const NetworkIdentifier viewerId("viewer", 1);
        ServerPlayer &viewer = owner.getPlayers().try_emplace(viewerId, viewerId, 1).first->second;
        viewer.moveToLevel(level);
        viewer.setPosition(Vector3f(8.5f, FLOOR + 40.0f, 8.5f));
        viewer.setLoginState(ServerPlayer::LoginState::Spawned);
        viewer.rememberSentChunk(0);
        int32_t brokenBlockEffects = 0;
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) != MinecraftPacketIds::LevelEvent)
                return false;
            ReadOnlyBinaryStream body(bytes);
            LevelEventPacket packet;
            packet.readHeader(body);
            packet.read(body, owner.getCodecContext());
            brokenBlockEffects += packet.mEventId == LevelEventPacket::Event::ParticleDestroy ? 1 : 0;
            return false;
        });
        Explosion breaking(owner, level, Vector3f(0.5f, FLOOR + 1.5f, 2.5f), SIZE, nullptr, true);
        require(breaking.explode(), "the breaking explosion did not run");
        require(brokenBlockEffects == 0, "an explosion sent the effects of a block broken by hand");
        BlockActionHandler::destroyBlock(owner, level, Vector3i(2, (int32_t) FLOOR - 1, 2),
                                         level.getBlockState(2, (int32_t) FLOOR - 1, 2), false, ItemStack::air());
        require(brokenBlockEffects == 1, "a broken block has no effects left");
        level.setBlockState(2, (int32_t) FLOOR - 1, 2, BlockState("minecraft:obsidian"));
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        owner.getPlayers().erase(viewerId);
        require(level.getBlockState(0, (int32_t) FLOOR + 1, 4).mName == "minecraft:air", "the dirt survived");
        require(level.getBlockState(0, (int32_t) FLOOR - 1, 2).mName == "minecraft:obsidian", "the obsidian broke");

        // a move through water meets the blocks behind it and nothing of the water
        for (int32_t x = -8; x <= -6; x++) {
            for (int32_t y = 0; y < 3; y++)
                level.setBlockState(x, (int32_t) FLOOR + 5 + y, 8, BlockState("minecraft:water"));
        }
        const AxisAlignedBB wet(-7.9f, FLOOR + 5.2f, 8.1f, -6.1f, FLOOR + 6.8f, 8.9f);
        require(level.getCollisionBoxes(wet, nullptr).empty(), "water gave a collision box");
        level.setBlockState(-7, (int32_t) FLOOR + 6, 8, BlockState("minecraft:obsidian"));
        require(level.getCollisionBoxes(wet, nullptr).size() == 1, "the block in the water was missed");
        // the answer from whole sections never calls free a place that holds a box
        require(!level.isFreeOfColliders(wet, nullptr), "a section with a block was called free");
        const AxisAlignedBB sky(-7.9f, 200.2f, 8.1f, 30.1f, 230.8f, 8.9f);
        require(level.isFreeOfColliders(sky, nullptr) && level.getCollisionBoxes(sky, nullptr).empty(),
                "the open sky was not called free");

        // a primed tnt leaves its block: the lever on it falls, one tick later as any lever
        const Vector3i lit(9, (int32_t) FLOOR + 20, 9);
        BlockState lever("minecraft:lever");
        lever.mStates = Tag::ofCompound();
        lever.mStates.putString("lever_direction", "up_north_south");
        lever.mStates.putByte("open_bit", 0);
        level.setBlockState(lit.x, lit.y, lit.z, BlockState("minecraft:tnt"));
        level.setBlockState(lit.x, lit.y + 1, lit.z, lever);
        level.setActiveColumns({BlockTickingQueue::column(lit.x >> 4, lit.z >> 4)});
        // only a level that knows its server tells a block its neighbour is gone: a server not started leaves it unset
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        TntBlock::prime(owner, level, lit, 1000);
        require(level.getBlockState(lit.x, lit.y, lit.z).mName == "minecraft:air", "the lit tnt stayed a block");
        level.tickBlockUpdates();
        level.setOwner(nullptr);
        level.setActiveColumns({});
        require(level.getBlockState(lit.x, lit.y + 1, lit.z).mName == "minecraft:air", "a lever hangs from lit tnt");

        // explosions that break nothing settled all at once on every core: far apart, each target hears of
        // one explosion only and gets exactly the push of the per ray reading
        for (int32_t x = 3; x <= 44; x++) {
            for (int32_t z = -2; z <= 2; z++)
                level.insertChunk(LevelChunk(x, z)).setPopulated(true);
        }
        std::vector<ExplosionBatch::QuietBlast> blasts;
        std::vector<ServerActor *> pushed;
        std::vector<Vector3f> pushes;
        for (int32_t rank = 0; rank < 20; rank++) {
            const int32_t baseX = 80 + rank * 30;
            for (int32_t x = -9; x <= 9; x++) {
                for (int32_t z = -9; z <= 9; z++)
                    level.setBlockState(baseX + x, (int32_t) FLOOR - 1, z, BlockState("minecraft:obsidian"));
            }
            // a step, a slab and a pillar, placed differently around each source
            level.setBlockState(baseX + 2 + rank % 3, (int32_t) FLOOR, rank % 4 - 2, BlockState("minecraft:obsidian"));
            level.setBlockState(baseX - 3, (int32_t) FLOOR, 1 - rank % 3, BlockState("minecraft:smooth_stone_slab"));
            level.setBlockState(baseX - 1, (int32_t) FLOOR + 1, 3, BlockState("minecraft:obsidian"));
            const Vector3f center((float) baseX + 0.5f, FLOOR + 0.06125f, 0.5f);
            blasts.push_back(ExplosionBatch::QuietBlast{center, SIZE, summoned});
            for (const Vector3f &offset: {Vector3f(4.3f, 0.0f, 0.4f), Vector3f(-5.2f, 0.0f, 0.9f),
                                          Vector3f(-1.4f, 2.2f, 4.6f), Vector3f(1.1f, 0.0f, -6.3f),
                                          Vector3f(6.0f, 1.5f, -2.0f)}) {
                const Vector3f spot(center.x + offset.x, FLOOR + offset.y, center.z + offset.z);
                pushed.push_back(owner.spawnPrimedTnt(level, spot, Vector3f(), 1000));
                pushes.push_back(expectedPush(level, center, spot));
            }
        }
        {
            ExplosionBatch quietBatch(owner);
            quietBatch.settleQuiet(level, blasts);
            // each explosion then ends as it does in a tick: what a shaped block left open is settled there
            for (size_t rank = 0; rank < blasts.size(); rank++) {
                require(quietBatch.isSettled(rank), "a quiet explosion was left whole");
                Explosion explosion(owner, level, blasts[rank].mSource, SIZE, summoned, true);
                explosion.setBatch(&quietBatch);
                explosion.setSettledAs(rank);
                require(explosion.explodeWithoutBlocks(), "a quiet explosion did not end");
            }
        }
        bool partly = false;
        for (size_t index = 0; index < pushed.size(); index++) {
            const Vector3f motion = pushed[index]->getMotion();
            const Vector3f &push = pushes[index];
            require(motion.x == push.x && motion.y == push.y && motion.z == push.z,
                    "quiet target " + std::to_string(index) + " was pushed " + std::to_string(motion.x) + " "
                            + std::to_string(motion.y) + " " + std::to_string(motion.z) + ", expected "
                            + std::to_string(push.x) + " " + std::to_string(push.y) + " " + std::to_string(push.z));
            pushed[index]->setMotion(Vector3f());
        }
        for (const Vector3f &push: pushes)
            partly = partly || (push.x == 0.0f && push.y == 0.0f && push.z == 0.0f);
        require(partly, "the quiet scene needs a hidden target");

        // the blocks that do something to an actor inside them say so: the contact pass skips the others
        for (const char *name: {"minecraft:cactus", "minecraft:web", "minecraft:detector_rail", "minecraft:end_gateway",
                                "minecraft:end_portal", "minecraft:honey_block", "minecraft:portal",
                                "minecraft:powder_snow", "minecraft:sweet_berry_bush", "minecraft:waterlily"}) {
            const Block *block = VanillaBlocks::fromIdentifier(name);
            require(block != nullptr && block->hearsActorsInside(), std::string(name) + " is not told of actors inside");
        }
        const Block *water = VanillaBlocks::fromIdentifier("minecraft:water");
        require(water == nullptr || !water->hearsActorsInside(), "water is told of actors inside");

        // a tnt whose fuse ends during the actor pass explodes at the end of that pass
        for (ServerActor *target: targets)
            target->setMotion(Vector3f());
        PrimedTntActor *fused = owner.spawnPrimedTnt(level, Vector3f(0.5f, FLOOR, 0.5f), Vector3f(), 1);
        const int64_t fusedId = fused->getUniqueId();
        level.setBlockState(1, (int32_t) FLOOR, 2, BlockState("minecraft:dirt"));
        owner.tickActors();
        require(level.getBlockState(1, (int32_t) FLOOR, 2).mName == "minecraft:air",
                "a tnt going off at the end of the pass broke no block");
        require(owner.getActors().find(fusedId) == owner.getActors().end(), "the exploded tnt is still there");

        // a crowd going off on plain ground in one tick digs it out
        for (int32_t x = 300; x <= 340; x++) {
            for (int32_t z = -10; z <= 10; z++) {
                for (int32_t y = 1; y <= 4; y++)
                    level.setBlockState(x, (int32_t) FLOOR - y, z, BlockState("minecraft:dirt"));
            }
        }
        for (int32_t index = 0; index < 600; index++)
            owner.spawnPrimedTnt(level, Vector3f(305.5f + (float) (index % 30), FLOOR, -7.5f + (float) (index / 30 % 15)),
                                 Vector3f(), 1);
        owner.tickActors();
        int32_t left = 0;
        for (int32_t x = 305; x <= 334; x++) {
            for (int32_t z = -7; z <= 7; z++)
                left += level.getBlockState(x, (int32_t) FLOOR - 1, z).mName == "minecraft:dirt" ? 1 : 0;
        }
        require(left == 0, std::to_string(left) + " blocks of ground survived a crowd of tnt standing on them");
        require(targets[0]->getMotion().x > 0.0f, "the tnt next to the blast was not pushed");

        // many explosions worked out apart: two on each platform, a dirt block next to the source hiding a
        // target from the first one only. Each target gets the push of the per ray reading of the blocks
        // as they stood for each explosion, the far platforms being left to the level
        std::vector<Vector3f> firstPushes;
        // the push once the dirt is gone and the slab still stands: the slab holds, breaks at the first
        // explosion or breaks at the second one, as the strength of the rays is drawn
        std::vector<Vector3f> slabPushes;
        // the ticks above left them a little motion of their own
        for (ServerActor *actor: pushed)
            actor->setMotion(Vector3f());
        for (int32_t rank = 0; rank < 20; rank++) {
            const int32_t baseX = 80 + rank * 30;
            for (size_t index = (size_t) rank * 5; index < (size_t) rank * 5 + 5; index++)
                slabPushes.push_back(expectedPush(level, blasts[(size_t) rank].mSource, pushed[index]->getPosition()));
            level.setBlockState(baseX + 1, (int32_t) FLOOR, 0, BlockState("minecraft:dirt"));
            for (size_t index = (size_t) rank * 5; index < (size_t) rank * 5 + 5; index++)
                firstPushes.push_back(expectedPush(level, blasts[(size_t) rank].mSource, pushed[index]->getPosition()));
        }
        {
            ExplosionBatch apartBatch(owner);
            std::vector<std::unique_ptr<Explosion>> owned;
            std::vector<Explosion *> apart;
            for (int round = 0; round < 2; round++) {
                for (const ExplosionBatch::QuietBlast &blast: blasts) {
                    owned.push_back(std::make_unique<Explosion>(owner, level, blast.mSource, SIZE, summoned, true));
                    owned.back()->setBatch(&apartBatch);
                    apart.push_back(owned.back().get());
                }
            }
            apartBatch.runApart(level, apart);
        }
        bool dirtHid = false;
        for (int32_t rank = 0; rank < 20; rank++) {
            const int32_t baseX = 80 + rank * 30;
            require(level.getBlockState(baseX + 1, (int32_t) FLOOR, 0).mName == "minecraft:air",
                    "the dirt next to an explosion worked out apart survived");
            for (size_t index = (size_t) rank * 5; index < (size_t) rank * 5 + 5; index++) {
                const Vector3f first = firstPushes[index];
                const Vector3f second = expectedPush(level, blasts[(size_t) rank].mSource, pushed[index]->getPosition());
                dirtHid = dirtHid || first.x != second.x || first.y != second.y || first.z != second.z;
                const Vector3f both(first.x + second.x, first.y + second.y, first.z + second.z);
                const Vector3f motion = pushed[index]->getMotion();
                const Vector3f &slab = slabPushes[index];
                const Vector3f held(first.x + slab.x, first.y + slab.y, first.z + slab.z);
                require((motion.x == both.x && motion.y == both.y && motion.z == both.z)
                                || (motion.x == held.x && motion.y == held.y && motion.z == held.z),
                        "apart target " + std::to_string(index) + " was pushed " + std::to_string(motion.x) + " "
                                + std::to_string(motion.y) + " " + std::to_string(motion.z) + ", expected "
                                + std::to_string(both.x) + " " + std::to_string(both.y) + " "
                                + std::to_string(both.z));
            }
        }
        require(dirtHid, "the dirt hid no target from the first explosion");

        // a plain block drops the same with no tool, the short way, as with one, the long way
        ItemStack stick;
        stick.mDefinition = owner.getItemDefinitions().getDefinition("minecraft:stick");
        stick.mCount = 1;
        for (const char *name: {"minecraft:dirt", "minecraft:cobblestone", "minecraft:oak_planks", "minecraft:obsidian",
                                "minecraft:sand", "minecraft:glass"}) {
            const BlockState state(name);
            const Vector3i place(0, (int32_t) FLOOR + 20, 0);
            for (int round = 0; round < 2; round++) {
                const std::vector<ItemStack> bare = BlockActionHandler::blockDrops(owner, &level, place, state, ItemStack());
                const std::vector<ItemStack> held = BlockActionHandler::blockDrops(owner, &level, place, state, stick);
                require(bare.size() == held.size(), std::string(name) + " drops differ in number with no tool");
                for (size_t index = 0; index < bare.size(); index++)
                    require(bare[index].mDefinition == held[index].mDefinition
                                    && bare[index].mBlockDefinition == held[index].mBlockDefinition
                                    && bare[index].mCount == held[index].mCount,
                            std::string(name) + " drops differ with no tool");
            }
        }

        // items removed during a tick leave the list together, the others keeping their order
        std::vector<std::unique_ptr<ItemActor>> &items = owner.getItemEntities();
        for (const std::unique_ptr<ItemActor> &item: items)
            item->setRemoved(true);
        ItemActorHandler::tickItemActors(owner);
        require(items.empty(), "removed items stayed in the list");
        ItemStack dirt;
        dirt.mDefinition = owner.getItemDefinitions().getDefinition("minecraft:dirt");
        dirt.mBlockDefinition = owner.getBlockDefinitions().getDefinition("minecraft:dirt");
        dirt.mCount = 1;
        std::vector<int64_t> ids;
        for (int32_t index = 0; index < 6; index++)
            ids.push_back(owner.dropItem(level, Vector3f(0.5f + 3.0f * (float) index, FLOOR + 30.0f, 20.5f), dirt,
                                         Vector3f(), 10)
                                  ->getUniqueId());
        items[1]->setRemoved(true);
        items[4]->setRemoved(true);
        ItemActorHandler::tickItemActors(owner);
        require(items.size() == 4 && items[0]->getUniqueId() == ids[0] && items[1]->getUniqueId() == ids[2]
                        && items[2]->getUniqueId() == ids[3] && items[3]->getUniqueId() == ids[5],
                "the items left after a removal are not the ones expected, in their order");

        // an item past the loaded chunks waits there: its fall makes no terrain
        const Vector3f beyond(5000.5f, FLOOR + 30.0f, 0.5f);
        ItemActor *waiting = owner.dropItem(level, beyond, dirt, Vector3f(0.1f, 0.0f, 0.0f), 10);
        require(!level.isChunkResident(5000 >> 4, 0), "dropping an item loaded its chunk");
        ItemActorHandler::tickItemActors(owner);
        require(!level.isChunkResident(5000 >> 4, 0), "a falling item made the terrain under it");
        require(waiting->getPosition().y == beyond.y, "an item fell where no chunk is loaded");
    }

    // how many of them moved in one tick, in the order they were lit; each falls from its first tick on
    std::vector<bool> movedInOneTick(ServerNetworkHandler &owner, const std::vector<PrimedTntActor *> &lit) {
        std::vector<float> heights;
        for (const PrimedTntActor *tnt: lit)
            heights.push_back(tnt->getPosition().y);
        owner.tickActors();
        std::vector<bool> moved;
        for (size_t index = 0; index < lit.size(); index++)
            moved.push_back(lit[index]->getPosition().y != heights[index]);
        return moved;
    }

    void tntTickLimit() {
        require(PropertiesSettings().getMaxTntPerTick() == 0, "the tnt of a tick are limited by default");

        ServerNetworkHandler owner("Tnt tick limit", "", 1);
        PropertiesSettings &settings = const_cast<PropertiesSettings &>(owner.getProperties());
        World &world = owner.getWorlds().getDefault();
        Level &overworld = world.getLevel(DimensionType::Overworld);
        Level &nether = world.getLevel(DimensionType::Nether);
        overworld.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        nether.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        const auto light = [&owner](Level &level, float x, int32_t fuse) {
            return owner.spawnPrimedTnt(level, Vector3f(x, 100.0f, 8.5f), Vector3f(), fuse);
        };
        // the oldest of all stands where no chunk is loaded: it takes the place of no other
        light(overworld, 5000.5f, 80);
        std::vector<PrimedTntActor *> lit;
        for (int32_t index = 0; index < 5; index++)
            lit.push_back(light(overworld, 1.5f + 3.0f * (float) index, index < 2 ? 4 : 80));
        const std::vector<PrimedTntActor *> other = {light(nether, 8.5f, 80)};

        require(movedInOneTick(owner, lit) == std::vector<bool>(5, true), "a tnt waited with no limit set");

        settings.setProperty("max-tnt-per-tick", "2");
        require(movedInOneTick(owner, lit) == std::vector<bool>({true, true, false, false, false}),
                "the two oldest tnt are not the ones ticked");
        const float netherHeight = other[0]->getPosition().y;
        owner.tickActors();
        require(other[0]->getPosition().y != netherHeight, "the tnt of a dimension count in another");

        // the fuse of the first two runs out here: their place goes to the next two
        owner.tickActors();
        const std::vector<PrimedTntActor *> left(lit.begin() + 2, lit.end());
        require(movedInOneTick(owner, left) == std::vector<bool>({true, true, false}),
                "the next tnt did not take the place of those gone off");

        settings.setProperty("max-tnt-per-tick", "0");
        require(movedInOneTick(owner, left) == std::vector<bool>(3, true), "a tnt still waits without a limit");
    }

    void blastsAllowed() {
        TntBlastTime time;
        time.record(100, 50.0);
        require(time.getAllowed(40, 50.0) == 80, "the time left is not shared out between the blasts");
        require(time.getAllowed(40, 70.0) == 40, "what the rest of the tick takes is not counted");
        require(time.getAllowed(40, 1000.0) == 20, "a slow server does not keep a share for the blasts");
        require(time.getAllowed(1, 1000.0) == 4, "no blast is let through");

        for (int32_t tick = 0; tick < 50; tick++)
            time.record(100, 10.0);
        const size_t cheaper = time.getAllowed(40, 10.0);
        require(cheaper >= 399 && cheaper <= 400, "the blasts got cheaper, no more are allowed");
        time.record(0, 0.0);
        require(time.getAllowed(40, 20.0) >= 199 && time.getAllowed(40, 20.0) <= 200,
                "a tick without blasts changed what one takes");
    }

    void tntTickTime() {
        require(PropertiesSettings().getMaxTntTickTime() == 0, "the time of the tnt is limited by default");

        ServerNetworkHandler owner("Tnt tick time", "", 1);
        PropertiesSettings &settings = const_cast<PropertiesSettings &>(owner.getProperties());
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.insertChunk(LevelChunk(0, 0)).setPopulated(true);

        std::vector<int64_t> due;
        for (int32_t index = 0; index < 6; index++)
            due.push_back(owner.spawnPrimedTnt(level, Vector3f(8.5f, 100.0f, 8.5f), Vector3f(), 1)->getUniqueId());
        PrimedTntActor *burning = owner.spawnPrimedTnt(level, Vector3f(2.5f, 250.0f, 2.5f), Vector3f(), 80);

        // so short a time lets the least number through
        settings.setProperty("max-tnt-tick-time", "1");
        const Vector3f waited = owner.getActor(due[5])->getPosition();
        owner.tickActors();
        for (size_t index = 0; index < due.size(); index++)
            require((owner.getActor(due[index]) == nullptr) == (index < 4), "the oldest tnt are not the ones gone off");
        const Vector3f still = owner.getActor(due[5])->getPosition();
        require(still.x == waited.x && still.y == waited.y && still.z == waited.z, "a tnt moved while it waits");
        require(burning->getPosition().y != 250.0f, "a tnt whose fuse still burns waits too");

        owner.tickActors();
        require(owner.getActor(due[4]) == nullptr && owner.getActor(due[5]) == nullptr, "the tnt left never go off");
    }
}

int main() {
    BedrockLog::addEndPoint(std::make_shared<ContentLogEndPoint>(false));

    int result = 0;
    try {
        blastResistances();
        creeperCrater();
        run();
        tntTickLimit();
        blastsAllowed();
        tntTickTime();
        LOG_INFO(LogAreaID::Server, "PASS: tnt blast");
    } catch (const std::exception &error) {
        LOG_ERROR(LogAreaID::Server, "FAIL: tnt blast: %s", error.what());
        result = 1;
    }

    BedrockLog::flush();
    return result;
}
