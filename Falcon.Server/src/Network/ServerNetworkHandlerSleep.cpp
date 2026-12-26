#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "World/Actor/ActorFlags.h"
#include "World/Actor/Movement/MovementConstants.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Actor/RideSystem.h"
#include "World/Level/Block/BedBlock.h"
#include "World/Level/Level.h"
#include "Protocol/Packets/AnimatePacket.h"
#include "Protocol/Packets/LevelEventGenericPacket.h"

#include <cmath>

namespace {
    const int64_t DAY_LENGTH_TICKS = Level::TICKS_PER_DAY;

    // BedBlock::use: network position of a sleeper above the bed's block position
    const float BED_SLEEP_HEIGHT = 0.90625f;

    // between two times a player lies down
    const int64_t SLEEP_COOLDOWN_TICKS = 40;

    bool countsForSleep(const ServerPlayer &player, const Level &level) {
        return player.isSpawned() && !player.isDead() && player.isIn(level) && !player.isSpectator();
    }
}

int32_t ServerNetworkHandler::getRequiredSleepers(int32_t players, int32_t percentage) {
    const float required = (float) players * ((float) percentage / 100.0f);
    const int32_t rounded = (int32_t) std::ceil(required);
    return rounded >= 2 ? rounded : 1;
}

bool ServerNetworkHandler::sleepOn(ServerPlayer &player, const Vector3i &head) {
    for (const auto &entry: mPlayers) {
        const ServerPlayer &other = entry.second;
        if (&other != &player && other.isSleeping() && other.getSleepingPosition() == head)
            return false;
    }

    if (player.isRiding())
        RideSystem::dismount(*this, player, false);
    RideSystem::ejectAll(*this, player);
    player.getFlags().set(ActorFlag::Gliding, false);

    player.setSleeping(head);
    player.resetSleepCounter();
    player.setNextSleepTick(mCurrentTick + SLEEP_COOLDOWN_TICKS);
    player.setSpawnPoint(head, player.getSpawnStandPositionHere(), player.getDimension(),
                         getWorldFor(player).getName());
    player.getFlags().set(ActorFlag::Sleeping, true);
    const float feetY = (float) head.y + BED_SLEEP_HEIGHT - MovementPhysics::PLAYER_SLEEPING_BASE_OFFSET;
    player.teleport(*this, Vector3f((float) head.x + 0.5f, feetY, (float) head.z + 0.5f));
    BedBlock::setOccupied(*this, getLevelFor(player), head, true);
    _sendEntityData(player);

    _updateSleepingPlayerList(getWorldFor(player));
    return true;
}

void ServerNetworkHandler::stopSleep(ServerPlayer &player) {
    if (!player.isSleeping())
        return;

    const Vector3i head = player.getSleepingPosition();
    EventSignal<PlayerBedLeaveAfterEvent> &bedLeave = mEventBus.after().mPlayerBedLeave;
    if (bedLeave.hasSubscribers()) {
        PlayerBedLeaveAfterEvent bedEvent(player, head);
        bedLeave.emit(bedEvent);
    }
    player.clearSleeping();
    player.getFlags().set(ActorFlag::Sleeping, false);
    _sendEntityData(player);

    bool bedStillUsed = false;
    for (const auto &entry: mPlayers) {
        if (entry.second.isSleeping() && entry.second.getSleepingPosition() == head)
            bedStillUsed = true;
    }
    if (!bedStillUsed)
        BedBlock::setOccupied(*this, getLevelFor(player), head, false);

    _updateSleepingPlayerList(getWorldFor(player));

    AnimatePacket wakeUp;
    wakeUp.mRuntimeActorId = player.getRuntimeId();
    wakeUp.mAction = AnimatePacket::Action::WakeUp;
    mNetworkHandler->send(player.getNetworkIdentifier(), wakeUp, mCodecContext);

    // the client stands itself up the same way on the wake up
    Level &level = getLevelFor(player);
    Vector3i standUp = head;
    const BlockState bedState = level.getBlockState(head.x, head.y, head.z);
    if (BedBlock::matches(bedState.mName)) {
        standUp = Vector3i(head.x, head.y + 1, head.z);
        Vector3i found;
        if (BedBlock::findStandUpPosition(level, head, player.getBedEnterPosition(), found))
            standUp = found;
        BedBlock::breakStrawBed(*this, level, head, player);
    }
    player.teleport(*this, Vector3f((float) standUp.x + 0.5f, (float) standUp.y + 0.1f, (float) standUp.z + 0.5f));
}

void ServerNetworkHandler::wakeSleepersAt(const Vector3i &head) {
    for (auto &entry: mPlayers) {
        if (entry.second.isSleeping() && entry.second.getSleepingPosition() == head)
            stopSleep(entry.second);
    }
}

void ServerNetworkHandler::_updateSleepingPlayerList(World &world) {
    const Level &level = world.getOverworld();
    int32_t players = 0;
    int32_t sleeping = 0;
    for (const auto &entry: mPlayers) {
        const ServerPlayer &player = entry.second;
        if (!countsForSleep(player, level))
            continue;

        players++;
        if (player.isSleeping())
            sleeping++;
    }

    const int32_t percentage = level.getGameRules().getInt("playerssleepingpercentage");
    const int32_t required = getRequiredSleepers(players, percentage);
    world.mEnoughPlayersSleeping = players > 0 && sleeping >= required;

    // the count a sleeper reads on its bed screen
    LevelEventGenericPacket packet;
    packet.mEventId = LevelEventGenericPacket::Event::SleepingPlayers;
    packet.mData.putInt("sleepingPlayerCount", sleeping);
    packet.mData.putInt("requiredSleepingPlayerCount", required);
    packet.mData.putInt("ableToSleep", percentage <= 100 ? 1 : 0);
    for (auto &entry: mPlayers) {
        if (entry.second.isSpawned() && &getWorldFor(entry.second) == &world)
            sendPacketTo(entry.first, packet);
    }
}

void ServerNetworkHandler::_tickSleep() {
    for (auto &entry: mPlayers) {
        ServerPlayer &player = entry.second;
        if (player.isSleeping()) {
            // the morning, the end of the storm or a bed gone wakes up
            const Vector3i &bed = player.getSleepingPosition();
            Level &level = getLevelFor(player);
            if (level.getSkyLightSubtracted() < BedBlock::MIN_SLEEP_SKY_DARKEN
                || !BedBlock::matches(level.getBlockState(bed.x, bed.y, bed.z).mName))
                stopSleep(player);
            else
                player.tickSleepCounter();
        }
        if (player.isSpawned())
            player.tickInsomnia(getLevelFor(player).getGameRules().getBool("doinsomnia"));
    }

    for (World *world: mWorlds.getWorlds())
        _tickSleep(*world);
}

void ServerNetworkHandler::_tickSleep(World &world) {
    if (!world.mEnoughPlayersSleeping)
        return;

    Level &level = world.getOverworld();
    int32_t players = 0;
    int32_t deepSleeping = 0;
    for (const auto &entry: mPlayers) {
        const ServerPlayer &player = entry.second;
        if (!countsForSleep(player, level))
            continue;

        players++;
        if (player.isSleeping() && player.isSleepingLongEnough())
            deepSleeping++;
    }

    const int32_t percentage = level.getGameRules().getInt("playerssleepingpercentage");
    if (players == 0 || deepSleeping < getRequiredSleepers(players, percentage))
        return;

    world.mEnoughPlayersSleeping = false;
    if (!level.isNight() && !level.isThundering())
        return;

    level.setTime(level.getTime() + DAY_LENGTH_TICKS - level.getDayTime());
    broadcastWorldTime(world);
    if (level.getGameRules().getBool("doweathercycle")) {
        if (level.isThundering())
            setThundering(world, false);
        if (level.isRaining())
            setRaining(world, false);
    }

    for (auto &entry: mPlayers) {
        if (entry.second.isSleeping() && entry.second.isIn(level))
            stopSleep(entry.second);
    }
}
