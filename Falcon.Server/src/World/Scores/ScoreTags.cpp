#include "World/Scores/ScoreTags.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Scores/Scoreboard.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <utility>

namespace {
    const ScoreboardObjective *shownObjective(Scoreboard &board) {
        const ScoreboardDisplay *display = board.getDisplay(Scoreboard::SLOT_BELOW_NAME);
        return display == nullptr ? nullptr : board.getObjective(display->mObjective);
    }

    std::string textFor(const ScoreboardObjective &objective, int32_t score) {
        return std::to_string(score) + " " + objective.mDisplayName;
    }

    // by actor: the game gives no text to an entity with a score
    std::unordered_map<int64_t, int32_t> playerScores(const Scoreboard &board, const ScoreboardObjective &objective) {
        const std::unordered_map<int64_t, int32_t> scores(objective.mScores.begin(), objective.mScores.end());
        std::unordered_map<int64_t, int32_t> players;
        for (const ScoreboardIdentity &identity: board.getIdentities()) {
            if (identity.mType != ScoreboardIdentityType::Player)
                continue;
            if (const auto score = scores.find(identity.mId); score != scores.end())
                players.emplace(identity.mActorId, score->second);
        }
        return players;
    }
}

std::string ScoreTags::textOf(Scoreboard &board, const ServerPlayer &player) {
    const ScoreboardObjective *objective = shownObjective(board);
    const ScoreboardIdentity *identity = objective == nullptr ? nullptr : board.findActor(player.getUniqueId());
    const int32_t *score = identity == nullptr ? nullptr : objective->find(identity->mId);
    return score == nullptr ? std::string() : textFor(*objective, *score);
}

void ScoreTags::update(ServerNetworkHandler &owner) {
    if (!std::exchange(mStale, false))
        return;

    const ScoreboardObjective *objective = shownObjective(owner.getScoreboard());
    std::unordered_map<int64_t, int32_t> scores;
    if (objective != nullptr)
        scores = playerScores(owner.getScoreboard(), *objective);

    for (auto &entry: owner.getPlayers()) {
        ServerPlayer &player = entry.second;
        const auto score = scores.find(player.getUniqueId());
        std::string text = score == scores.end() ? std::string() : textFor(*objective, score->second);
        if (text == player.getScoreTag())
            continue;
        player.setScoreTag(std::move(text));
        if (!player.isSpawned() || !owner.isTransportReady())
            continue;

        SetActorDataPacket packet;
        packet.mRuntimeActorId = (int64_t) player.getRuntimeId();
        packet.mTick = std::max<int64_t>(0, player.getMovementInputs().lastProcessedTick());
        EntityDataEntry tag;
        tag.mId = ActorFlags::SCORE_TAG_DATA_ID;
        tag.mFormat = EntityDataFormat::String;
        tag.mStringValue = player.getScoreTag();
        packet.mMetadata.mEntries.push_back(std::move(tag));
        owner.sendToPlayerViewers(player, packet, true);
    }
}
