#include "Network/ServerNetworkHandler.h"
#include "World/Level/BaseGameVersion.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/BlockTickingQueue.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // "*" and anything unreadable follow the running game; a pinned version compares part by part
    void baseGameVersion() {
        require(!BaseGameVersion::parse("*").isBefore(1, 26, 60), "\"*\" counted as an old world");
        require(!BaseGameVersion::parse("").isBefore(1, 26, 60), "a world without a version counted as old");
        require(!BaseGameVersion::parse("1.x.0").isBefore(1, 26, 60), "a malformed version counted as old");
        require(BaseGameVersion::parse("1.26.50").isBefore(1, 26, 60), "1.26.50 did not count as older");
        require(BaseGameVersion::parse("1.21").isBefore(1, 26, 60), "1.21 did not count as older");
        require(!BaseGameVersion::parse("1.26.60").isBefore(1, 26, 60), "1.26.60 counted as older than itself");
        require(!BaseGameVersion::parse("1.27.0").isBefore(1, 26, 60), "1.27.0 counted as older");
    }

    // the bottom frame shows over a block that neither supports the scaffolding nor is scaffolding
    void scaffoldingBottom() {
        ServerNetworkHandler owner("Scaffolding", "", 1);
        Level &level = owner.getWorlds().getDefault().getLevel(DimensionType::Overworld);
        level.setOwner(&owner);
        level.setSpawnPosition(Vector3i(500, 64, 500));
        level.setActiveColumns({BlockTickingQueue::column(0, 0)});
        level.getChunk(0, 0);
        for (int x = 0; x < 16; ++x) {
            for (int z = 0; z < 16; ++z) {
                for (int y = 60; y <= 72; ++y)
                    level.setBlockState(x, y, z, BlockState(BlockNames::AIR));
            }
        }
        require(level.derivedStatesUpdateNeighbours(), "a world without a pinned version kept the old updates");

        const BlockState stone = VanillaBlocks::STONE().toBlockState();
        const BlockState scaffolding = VanillaBlocks::SCAFFOLDING().toBlockState();
        require(scaffolding.mStates.contains("bottom"), "scaffolding has no bottom state");
        const auto bottom = [&](const Vector3i &at) {
            return level.getBlockState(at.x, at.y, at.z).mStates.getByte("bottom", 0) != 0;
        };
        const Vector3i base(4, 64, 4), tower(4, 65, 4), top(4, 66, 4), hanging(5, 66, 4), under(5, 65, 4);
        level.setBlock(base, stone, true);
        level.setBlock(tower, scaffolding, true);
        level.setBlock(top, scaffolding, true);
        level.setBlock(hanging, scaffolding, true);
        require(level.getBlockState(hanging.x, hanging.y, hanging.z).mName == BlockNames::SCAFFOLDING,
                "the hanging scaffolding fell");
        require(!bottom(tower), "scaffolding on stone showed its bottom");
        require(!bottom(top), "scaffolding on scaffolding showed its bottom");
        require(bottom(hanging), "scaffolding over air hid its bottom");

        level.setBlock(under, stone, true);
        require(!bottom(hanging), "scaffolding kept its bottom once stone went under it");
        level.setBlock(under, BlockState(BlockNames::AIR), true);
        require(bottom(hanging), "scaffolding hid its bottom once the stone under it went");
    }
}

int main() {
    try {
        baseGameVersion();
        scaffoldingBottom();
    } catch (const std::exception &error) {
        std::cerr << "Scaffolding regression failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
