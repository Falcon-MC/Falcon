#include "Network/ServerNetworkHandler.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Misc/PrimedTntActor.h"
#include "World/Actor/Mob/MobActor.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Block/Systems/BlockContactSystem.h"
#include "World/Level/Block/Systems/FireSystem.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Explosion.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    const Vector3i FLAME(0, 100, 0);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Hearth {
        ServerNetworkHandler mOwner{"Fire", "", 1};
        Level &mLevel = mOwner.getWorlds().getDefault().getLevel(DimensionType::Overworld);

        Hearth() {
            mLevel.setOwner(&mOwner);
            mLevel.setSpawnPosition(Vector3i(500, 64, 500));
            for (int32_t x = -1; x <= 1; x++) {
                for (int32_t z = -1; z <= 1; z++)
                    mLevel.insertChunk(LevelChunk(x, z)).setPopulated(true);
            }
            for (int32_t x = -8; x < 8; x++) {
                for (int32_t z = -8; z < 8; z++)
                    mLevel.setBlockState(x, 99, z, BlockState("minecraft:stone"));
            }
        }

        std::string at(const Vector3i &position) {
            return mLevel.getBlockState(position.x, position.y, position.z).mName;
        }

        void set(const Vector3i &position, const BlockState &state) {
            mLevel.setBlockState(position.x, position.y, position.z, state);
        }

        void light(const char *fire, int32_t age) {
            Tag states = Tag::ofCompound();
            states.putInt("age", age);
            set(FLAME, BlockState(fire, states));
        }

        void burn() {
            FireSystem::onScheduledUpdate(mOwner, mLevel, FLAME, mLevel.getBlockState(FLAME.x, FLAME.y, FLAME.z));
        }
    };

    void lightsTnt() {
        Hearth hearth;
        const Vector3i tnt(1, 100, 0);
        hearth.set(tnt, BlockState("minecraft:tnt"));
        for (int32_t tick = 0; tick < 400 && hearth.at(tnt) == "minecraft:tnt"; tick++) {
            hearth.light("minecraft:fire", 0);
            hearth.burn();
        }
        require(hearth.at(tnt) == BlockNames::AIR, "fire did not take the TNT beside it");
        bool primed = false;
        for (auto &entry: hearth.mOwner.getActorMap())
            primed = primed || dynamic_cast<const PrimedTntActor *>(entry.second.get()) != nullptr;
        require(primed, "TNT burned without being lit");
    }

    void soulFireStaysPut() {
        Hearth hearth;
        const Vector3i wool(1, 100, 0);
        hearth.set(Vector3i(0, 99, 0), BlockState("minecraft:soul_sand"));
        hearth.set(wool, BlockState("minecraft:white_wool"));
        hearth.light("minecraft:soul_fire", 0);
        for (int32_t tick = 0; tick < 400; tick++)
            hearth.burn();
        require(hearth.at(FLAME) == "minecraft:soul_fire", "soul fire went out on soul sand");
        require(hearth.at(wool) == "minecraft:white_wool", "soul fire burned the wool beside it");
    }

    void endBedrockKeepsFire() {
        Hearth hearth;
        Tag states = Tag::ofCompound();
        states.putByte("infiniburn_bit", 1);
        hearth.set(Vector3i(0, 99, 0), BlockState("minecraft:bedrock", states));
        hearth.light("minecraft:fire", 0);
        for (int32_t tick = 0; tick < 200; tick++)
            hearth.burn();
        require(hearth.at(FLAME) == "minecraft:fire", "fire went out on the end's bedrock");
    }

    void burnsWhatOverlaps() {
        Hearth hearth;
        hearth.light("minecraft:fire", 0);
        // feet in the next block, a side in the fire
        auto *husk = dynamic_cast<MobActor *>(
                hearth.mOwner.spawnActor(hearth.mLevel, "minecraft:husk", Vector3f(1.2f, 100.0f, 0.5f)));
        require(husk != nullptr, "no husk to burn");
        const float health = husk->getHealth();
        BlockContactSystem::tick(hearth.mOwner, *husk);
        require(husk->getHealth() < health && husk->isOnFire(), "a husk overlapping fire did not burn");
    }

    // a blast on the ground throws a mob up, towards its eyes, and a wide one feels it from nearer
    void blastThrowsUp() {
        Hearth hearth;
        auto *husk = dynamic_cast<MobActor *>(
                hearth.mOwner.spawnActor(hearth.mLevel, "minecraft:husk", Vector3f(3.5f, 100.0f, 0.5f)));
        require(husk != nullptr, "no husk to throw");
        husk->setMotion(Vector3f(0.0f, 0.0f, 0.0f));
        const float health = husk->getHealth();
        Explosion explosion(hearth.mOwner, hearth.mLevel, Vector3f(0.5f, 100.49f, 0.5f), 2.0, nullptr, false);
        explosion.explodeWithoutBlocks();
        require(husk->getHealth() < health, "the blast did not hurt the husk");
        require(husk->getMotion().y > 0.0f && husk->getMotion().x > 0.0f, "the blast did not throw the husk up and away");
    }
}

int main() {
    const std::filesystem::path originalRoot = ServerPaths::getRoot();
    const std::filesystem::path directory =
            std::filesystem::temp_directory_path()
            / ("falcon-fire-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        EntityDefinitions::initialize();
        lightsTnt();
        soulFireStaysPut();
        endBedrockKeepsFire();
        burnsWhatOverlaps();
        blastThrowsUp();
        std::cout << "fire checks passed\n";
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
