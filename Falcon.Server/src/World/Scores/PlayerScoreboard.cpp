#include "World/Scores/PlayerScoreboard.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RemoveObjectivePacket.h"
#include "Protocol/Packets/SetDisplayObjectivePacket.h"
#include "Protocol/Packets/SetScorePacket.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Scores/Scoreboard.h"

#include <span>
#include <utility>

namespace {
    void forget(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &objective) {
        RemoveObjectivePacket packet;
        packet.mObjectiveId = objective;
        owner.sendPacketTo(player.getNetworkIdentifier(), packet);
    }

    void sendLines(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &objective,
                   std::span<const std::string> before, std::span<const std::string> after, size_t offset = 0) {
        SetScorePacket removed;
        removed.mAction = SetScorePacket::Action::Remove;
        SetScorePacket changed;
        changed.mAction = SetScorePacket::Action::Change;
        for (size_t index = 0; index < before.size() || index < after.size(); ++index) {
            if (index < before.size() && index < after.size() && before[index] == after[index])
                continue;
            ScoreInfoEntry row;
            row.mScoreboardId = owner.getScoreboard().personalRowId(offset + index);
            row.mObjectiveId = objective;
            if (index < before.size())
                removed.mInfos.push_back(row);
            if (index < after.size()) {
                row.mType = ScorerType::Fake;
                row.mScore = (int32_t) (offset + index) + 1;
                row.mName = after[index];
                changed.mInfos.push_back(std::move(row));
            }
        }
        if (!removed.mInfos.empty())
            owner.sendPacketTo(player.getNetworkIdentifier(), removed);
        if (!changed.mInfos.empty())
            owner.sendPacketTo(player.getNetworkIdentifier(), changed);
    }
}

void PlayerScoreboard::show(ServerNetworkHandler &owner, ServerPlayer &player, const LoadedPlugin *plugin,
                            std::string title, std::vector<std::string> lines) {
    mPlugin = plugin;
    if (active() && mTitle == title) {
        if (mLines != lines) {
            auto previous = std::move(mLines);
            mLines = std::move(lines);
            sendLines(owner, player, mObjective, previous, mLines);
        }
        return;
    }

    if (active()) {
        forget(owner, player, mObjective);
        mObjective.clear();
    } else {
        const Scoreboard &board = owner.getScoreboard();
        const ScoreboardDisplay *shared = board.getDisplay(Scoreboard::SLOT_SIDEBAR);
        // a score removed while the shared sidebar is hidden must not reappear when it comes back
        if (shared != nullptr && !board.isDisplayedOutsideSidebar(shared->mObjective))
            forget(owner, player, shared->mObjective);
    }
    mTitle = std::move(title);
    mLines = std::move(lines);
    sync(owner, player);
}

bool PlayerScoreboard::setLine(ServerNetworkHandler &owner, ServerPlayer &player, const LoadedPlugin *plugin,
                               std::size_t index, const char *text) {
    if (!ownedBy(plugin) || index >= mLines.size())
        return false;
    if (mLines[index] == text)
        return true;

    const std::string previous = std::exchange(mLines[index], std::string(text));
    sendLines(owner, player, mObjective, {&previous, 1}, {&mLines[index], 1}, index);
    return true;
}

void PlayerScoreboard::sync(ServerNetworkHandler &owner, ServerPlayer &player) {
    // a shared objective may have taken the name since this sidebar was first shown
    if (!active() || owner.getScoreboard().getObjective(mObjective) != nullptr) {
        if (active())
            forget(owner, player, mObjective);
        mObjective = "falcon.hud";
        for (unsigned suffix = 1; owner.getScoreboard().getObjective(mObjective) != nullptr; ++suffix)
            mObjective = "falcon.hud" + std::to_string(suffix);
    }

    SetDisplayObjectivePacket display;
    display.mDisplaySlot = Scoreboard::SLOT_SIDEBAR;
    display.mObjectiveId = mObjective;
    display.mDisplayName = mTitle;
    display.mCriteria = Scoreboard::CRITERIA_DUMMY;
    display.mSortOrder = (int32_t) ObjectiveSortOrder::Ascending;
    owner.sendPacketTo(player.getNetworkIdentifier(), display);
    sendLines(owner, player, mObjective, {}, mLines);
}

bool PlayerScoreboard::remove(ServerNetworkHandler &owner, ServerPlayer &player, const LoadedPlugin *plugin) {
    if (!ownedBy(plugin))
        return false;
    const std::string objective = std::move(mObjective);
    *this = {};
    if (player.isSpawned() && owner.isTransportReady()) {
        forget(owner, player, objective);
        owner.restoreScoreboardSidebar(player);
    }
    return true;
}
