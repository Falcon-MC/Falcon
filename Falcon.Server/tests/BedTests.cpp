#include "Core/Event/EventBus.h"
#include "Network/ServerNetworkHandler.h"
#include "World/Actor/ActorDamageSource.h"
#include "World/Actor/Definition/EntityDefinitions.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Block/BedBlock.h"
#include "World/Level/Block/BlockNames.h"
#include "World/Level/Block/VanillaBlocks.h"
#include "World/Level/Level.h"
#include "World/Level/LightSystem.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
    // direction 0: the head lies south of the foot
    const Vector3i HEAD(8, 64, 8);
    const Vector3i FOOT(8, 64, 7);

    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    BlockState bedPart(bool head) {
        BlockState state(BlockNames::BED);
        state.mStates.putInt("direction", 0);
        state.mStates.putByte("head_piece_bit", head ? 1 : 0);
        state.mStates.putByte("occupied_bit", 0);
        return state;
    }

    // a bed on stone in a cleared area, the player beside it
    struct BedFixture {
        ServerNetworkHandler mOwner{"Bed", "", 1};
        World &mWorld = mOwner.getWorlds().getDefault();
        Level &mLevel;
        ServerPlayer mPlayer{NetworkIdentifier{}, 100};

        explicit BedFixture(DimensionType dimension = DimensionType::Overworld) : mLevel(mWorld.getLevel(dimension)) {
            mLevel.getChunk(0, 0);
            for (int x = 0; x < 16; ++x) {
                for (int z = 0; z < 16; ++z) {
                    for (int y = 60; y <= 72; ++y)
                        mLevel.setBlockState(x, y, z, BlockState(BlockNames::AIR));
                    mLevel.setBlockState(x, 63, z, VanillaBlocks::STONE().toBlockState());
                }
            }
            mLevel.setBlockState(HEAD.x, HEAD.y, HEAD.z, bedPart(true));
            mLevel.setBlockState(FOOT.x, FOOT.y, FOOT.z, bedPart(false));

            mPlayer.moveToLevel(mLevel);
            mPlayer.setPosition(Vector3f(7.5f, 64.0f, 8.5f));
        }

        Vector3i standUp(const Vector3f &previous) {
            Vector3i found;
            require(BedBlock::findStandUpPosition(mLevel, HEAD, previous, found), "no stand up position was found");
            return found;
        }
    };

    void cancelledBedExplosion() {
        BedFixture fixture(DimensionType::Nether);
        fixture.mLevel.getGameRules().setFromString("respawnblocksexplode", "true");
        auto &signal = fixture.mOwner.getEventBus().before().mBlockExplode;
        int calls = 0;
        const auto token = signal.subscribe([&](BlockExplodeBeforeEvent &event) {
            ++calls;
            require(event.mPlayer == &fixture.mPlayer && event.mBlockPosition == FOOT,
                    "the bed explosion reported the wrong source");
            event.cancel();
        });
        BedBlock::use(fixture.mOwner, fixture.mPlayer, FOOT, bedPart(false));
        signal.unsubscribe(token);
        require(calls == 1, "the bed did not offer exactly one explosion veto");
        for (const Vector3i &pos: {HEAD, FOOT})
            require(fixture.mLevel.getBlockState(pos.x, pos.y, pos.z).mName == BlockNames::BED,
                    "cancelling the explosion removed a bed half");
    }

    void standUpPosition() {
        BedFixture fixture;
        // rotation 2 turns the first offset (1, 0, 0) to the west of the head
        require(fixture.standUp(Vector3f(7.0f, 65.62f, 8.0f)) == Vector3i(7, 64, 8), "the first offset was not kept");
        // lying down from the east takes the mirrored table
        require(fixture.standUp(Vector3f(9.0f, 65.62f, 8.0f)) == Vector3i(9, 64, 8),
                "the other side did not mirror the offsets");
        Vector3i fromFoot;
        require(BedBlock::findStandUpPosition(fixture.mLevel, FOOT, Vector3f(7.0f, 65.62f, 8.0f), fromFoot)
                        && fromFoot == Vector3i(7, 64, 8),
                "the search did not start from the head");

        // magma below is only a fallback, the next safe offset wins
        fixture.mLevel.setBlockState(7, 63, 8, BlockState(BlockNames::MAGMA));
        require(fixture.standUp(Vector3f(7.0f, 65.62f, 8.0f)) == Vector3i(7, 64, 7), "magma was not avoided");

        // a solid block or one without floor is skipped
        fixture.mLevel.setBlockState(7, 63, 8, VanillaBlocks::STONE().toBlockState());
        fixture.mLevel.setBlockState(7, 64, 8, VanillaBlocks::STONE().toBlockState());
        require(fixture.standUp(Vector3f(7.0f, 65.62f, 8.0f)) == Vector3i(7, 64, 7), "a solid block was taken");
    }

    void wakeUp() {
        BedFixture fixture;
        require(fixture.mOwner.sleepOn(fixture.mPlayer, HEAD), "the player could not lie down");
        fixture.mPlayer.setBedEnterPosition(Vector3f(7.5f, 65.62f, 8.5f));
        fixture.mOwner.stopSleep(fixture.mPlayer);
        const Vector3f position = fixture.mPlayer.getPosition();
        require(std::fabs(position.x - 7.5f) < 0.001f && std::fabs(position.y - 64.1f) < 0.001f
                        && std::fabs(position.z - 8.5f) < 0.001f,
                "the player did not stand up beside the bed");
    }

    // a sleeper does not choke in its bed; any other hurt gets it up
    void hurtAsleep() {
        BedFixture fixture;
        ServerPlayer &player = fixture.mPlayer;
        player.getAttributes() = ActorAttributes::createPlayerDefaults();
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        require(fixture.mOwner.sleepOn(player, HEAD), "the player could not lie down");
        const auto hurtBy = [&](const char *key) {
            return fixture.mOwner.hurt(player, 1.0f, ActorDamageSource::environment(key, "sleeper"));
        };
        require(hurtBy("death.attack.inWall") == DamageResult::Ignored && player.isSleeping(),
                "a block over the bed hurt or woke the sleeper");
        require(hurtBy("death.attack.magic") == DamageResult::Dealt && !player.isSleeping(),
                "a hurt sleeper stayed in its bed");
    }

    void strawBed() {
        BedFixture fixture;
        fixture.mLevel.setBlockState(HEAD.x, HEAD.y, HEAD.z, BlockState(BlockNames::STRAW_BED, bedPart(true).mStates));
        fixture.mLevel.setBlockState(FOOT.x, FOOT.y, FOOT.z, BlockState(BlockNames::STRAW_BED, bedPart(false).mStates));
        require(fixture.mOwner.sleepOn(fixture.mPlayer, HEAD), "the player could not lie on straw");
        fixture.mOwner.stopSleep(fixture.mPlayer);
        require(fixture.mLevel.getBlockState(HEAD.x, HEAD.y, HEAD.z).mName == BlockNames::AIR
                        && fixture.mLevel.getBlockState(FOOT.x, FOOT.y, FOOT.z).mName == BlockNames::AIR,
                "a straw bed served twice");
    }

    bool liesDownAt(int64_t time, bool thunderStorm) {
        BedFixture fixture;
        fixture.mLevel.setTime(time);
        if (thunderStorm) {
            fixture.mLevel.setRainingState(true);
            fixture.mLevel.setThunderingState(true);
            for (int i = 0; i < 100; ++i)
                fixture.mLevel.tickWeatherLevels();
        }
        fixture.mLevel.updateSkyLightSubtracted();
        BedBlock::use(fixture.mOwner, fixture.mPlayer, HEAD, fixture.mLevel.getBlockState(HEAD.x, HEAD.y, HEAD.z));
        return fixture.mPlayer.isSleeping();
    }

    void stormVeto() {
        BedFixture fixture;
        auto &owner = fixture.mOwner;
        auto &level = fixture.mLevel;
        require(owner.setWeather(fixture.mWorld, true, true, 250), "could not start a storm");
        auto &signal = owner.getEventBus().before().mThunderChange;
        int calls = 0;
        const auto token = signal.subscribe([&](WeatherChangeBeforeEvent &event) {
            ++calls;
            event.cancel();
        });
        owner.setRaining(fixture.mWorld, false);
        require(calls == 1 && level.isThundering() && level.getRainTime() == 250 && level.getThunderTime() == 250,
                "clearing rain ignored the veto on ending a storm");
        signal.unsubscribe(token);
        owner.setRaining(fixture.mWorld, false);
        owner.setRaining(fixture.mWorld, true);
        require(level.isRaining() && !level.isThundering(), "rain restored an old thunder flag");
    }

    void sleepTime() {
        // the sky darkening: 3 at 12540, 4 at 12550, 6 at 13000
        BedFixture fixture;
        fixture.mLevel.setTime(12540);
        require(LightSystem::calculateSkyLightSubtracted(fixture.mLevel) == 3, "the dusk darkening is not 3");
        fixture.mLevel.setTime(12550);
        require(LightSystem::calculateSkyLightSubtracted(fixture.mLevel) == 4, "the darkening did not reach 4");
        fixture.mLevel.setTime(13000);
        require(LightSystem::calculateSkyLightSubtracted(fixture.mLevel) == 6, "the night darkening is not 6");

        require(liesDownAt(13000, false), "the player could not sleep at 13000 under a clear sky");
        require(!liesDownAt(12000, false), "the player slept at 12000 under a clear sky");
        require(liesDownAt(6000, true), "a thunderstorm at noon did not let the player sleep");
    }

    // every player reads in the chat that someone lies down
    void bedUsedOverAndOver() {
        BedFixture fixture;
        fixture.mLevel.setTime(13000);
        fixture.mLevel.updateSkyLightSubtracted();
        const auto useBed = [&fixture]() {
            BedBlock::use(fixture.mOwner, fixture.mPlayer, HEAD, fixture.mLevel.getBlockState(HEAD.x, HEAD.y, HEAD.z));
            return fixture.mPlayer.isSleeping();
        };
        require(useBed(), "the player could not lie down");
        const int64_t next = fixture.mPlayer.getNextSleepTick();
        require(next > fixture.mOwner.getCurrentTick(), "lying down again has no delay");
        fixture.mOwner.stopSleep(fixture.mPlayer);
        require(!useBed(), "the player lay down again at once");
        fixture.mPlayer.setNextSleepTick(fixture.mOwner.getCurrentTick());
        require(useBed(), "the player could not lie down once the delay was over");
    }
}

int main() {
    try {
        EntityDefinitions::initialize();
        cancelledBedExplosion();
        standUpPosition();
        wakeUp();
        hurtAsleep();
        strawBed();
        stormVeto();
        sleepTime();
        bedUsedOverAndOver();
        std::cout << "bed checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cout << error.what() << '\n';
        return 1;
    }
}
