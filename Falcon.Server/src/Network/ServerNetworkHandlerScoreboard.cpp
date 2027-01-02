#include "Network/ServerNetworkHandler.h"
#include "Network/ServerNetworkHandlerState.h"

#include "Core/Debug/BedrockLog.h"
#include "Protocol/Packets/RemoveObjectivePacket.h"
#include "Protocol/Packets/SetDisplayObjectivePacket.h"
#include "Protocol/Packets/SetScorePacket.h"
#include "Protocol/Packets/SetScoreboardIdentityPacket.h"

#include <stdexcept>
#include <unordered_map>

namespace {
    SetDisplayObjectivePacket displayPacket(const std::string &slot, const ScoreboardObjective *objective,
                                            ObjectiveSortOrder order) {
        SetDisplayObjectivePacket packet;
        packet.mDisplaySlot = slot;
        // a cleared slot sends empty strings and sort order 0
        packet.mObjectiveId = objective == nullptr ? std::string() : objective->mName;
        packet.mDisplayName = objective == nullptr ? std::string() : objective->mDisplayName;
        packet.mCriteria = objective == nullptr ? std::string() : objective->mCriteria;
        packet.mSortOrder = objective == nullptr ? 0 : (int32_t) order;
        return packet;
    }

    ScoreInfoEntry scoreEntry(const ScoreboardObjective &objective, const ScoreboardIdentity &identity, int32_t score,
                              const std::string &name) {
        ScoreInfoEntry info;
        info.mScoreboardId = identity.mId;
        info.mObjectiveId = objective.mName;
        info.mScore = score;
        if (identity.mType == ScoreboardIdentityType::Player) {
            info.mType = ScorerType::Player;
            info.mActorId = identity.mActorId;
        } else if (identity.mType == ScoreboardIdentityType::Entity) {
            info.mType = ScorerType::Entity;
            info.mActorId = identity.mActorId;
        } else {
            info.mType = ScorerType::Fake;
            info.mName = name;
        }
        return info;
    }

    // every score of the objective, in one packet
    SetScorePacket scoresPacket(ServerNetworkHandler &owner, const ScoreboardObjective &objective) {
        SetScorePacket packet;
        packet.mAction = SetScorePacket::Action::Change;
        packet.mInfos.reserve(objective.mScores.size());

        const Scoreboard &scoreboard = owner.getScoreboard();
        const auto &identities = scoreboard.getIdentities();
        // small objectives cost less to scan than to index
        std::unordered_map<int64_t, const ScoreboardIdentity *> byId;
        if (objective.mScores.size() >= 64 && identities.size() >= 64) {
            byId.reserve(identities.size());
            for (const ScoreboardIdentity &identity: identities)
                byId.try_emplace(identity.mId, &identity);
        }

        for (const auto &score: objective.mScores) {
            const ScoreboardIdentity *identity = nullptr;
            if (byId.empty()) {
                identity = scoreboard.findIdentity(score.first);
            } else {
                const auto found = byId.find(score.first);
                if (found != byId.end())
                    identity = found->second;
            }
            if (identity != nullptr)
                packet.mInfos.push_back(scoreEntry(objective, *identity, score.second, identity->mFakeName));
        }
        return packet;
    }
}

void ServerNetworkHandler::_bindScoreboard() {
    const auto broadcast = [this](const Packet &packet, auto accepts) {
        if (mNetworkHandler == nullptr)
            return;
        for (auto &[id, player]: mPlayers) {
            if (player.isSpawned() && accepts(player))
                mNetworkHandler->send(id, packet, mCodecContext);
        }
    };
    const auto broadcastScore = [this, broadcast](const Packet &packet, const std::string &objective) {
        const bool sidebarOnly = !mScoreboard.isDisplayedOutsideSidebar(objective);
        broadcast(packet, [sidebarOnly](ServerPlayer &player) {
            return !sidebarOnly || !player.getPersonalScoreboard().active();
        });
    };

    Scoreboard::Listener listener;
    // clients only track the objectives shown in a slot
    listener.mScoreChanged = [this, broadcastScore](const ScoreboardObjective &objective,
                                                    const ScoreboardIdentity &identity, int32_t score) {
        if (!mScoreboard.isDisplayed(objective.mName))
            return;
        mState->mScoreTags.invalidate();
        SetScorePacket packet;
        packet.mAction = SetScorePacket::Action::Change;
        packet.mInfos.push_back(scoreEntry(objective, identity, score, identity.mFakeName));
        broadcastScore(packet, objective.mName);
    };
    listener.mScoreRemoved = [this, broadcastScore](const ScoreboardObjective &objective,
                                                    const ScoreboardIdentity &identity) {
        if (!mScoreboard.isDisplayed(objective.mName))
            return;
        mState->mScoreTags.invalidate();
        ScoreInfoEntry info;
        info.mScoreboardId = identity.mId;
        info.mObjectiveId = objective.mName;
        info.mType = ScorerType::Invalid;
        SetScorePacket packet;
        packet.mAction = SetScorePacket::Action::Remove;
        packet.mInfos.push_back(info);
        broadcastScore(packet, objective.mName);
    };
    listener.mObjectiveRemoved = [this, broadcast](const std::string &objective) {
        mState->mScoreTags.invalidate();
        RemoveObjectivePacket packet;
        packet.mObjectiveId = objective;
        broadcast(packet, [&objective](ServerPlayer &player) {
            return player.getPersonalScoreboard().objective() != objective;
        });
    };
    listener.mDisplayChanged = [this, broadcast](const std::string &slot, const ScoreboardObjective *objective,
                                                 ObjectiveSortOrder order) {
        mState->mScoreTags.invalidate();
        const bool sidebar = slot == Scoreboard::SLOT_SIDEBAR;
        const auto visible = [sidebar](ServerPlayer &player) {
            return !sidebar || !player.getPersonalScoreboard().active();
        };
        broadcast(displayPacket(slot, objective, order), [&](ServerPlayer &player) {
            if (!visible(player))
                return false;
            PlayerScoreboard &personal = player.getPersonalScoreboard();
            if (personal.active() && objective != nullptr && personal.objective() == objective->mName)
                personal.sync(*this, player);
            return true;
        });
        if (objective != nullptr && !objective->mScores.empty())
            broadcast(scoresPacket(*this, *objective), visible);
    };
    listener.mIdentityChanged = [broadcast](const ScoreboardIdentity &identity, bool added) {
        if (identity.mType != ScoreboardIdentityType::Player)
            return;
        SetScoreboardIdentityPacket packet;
        packet.mAction = added ? SetScoreboardIdentityPacket::Action::Add : SetScoreboardIdentityPacket::Action::Remove;
        ScoreboardIdentityEntry entry;
        entry.mScoreboardId = identity.mId;
        entry.mPlayerId = identity.mActorId;
        packet.mEntries.push_back(entry);
        broadcast(packet, [](ServerPlayer &) { return true; });
    };
    mScoreboard.setListener(std::move(listener));
}

void ServerNetworkHandler::loadScoreboard() {
    mScoreboardUnreadable = false;
    Level &overworld = mWorlds.getDefault().getOverworld();
    Tag saved;
    if (!overworld.loadSavedData(Scoreboard::STORAGE_KEY, saved, false)) {
        // unreadable is not absent: an empty save would replace the only copy
        if (overworld.hasSavedData(Scoreboard::STORAGE_KEY)) {
            mScoreboardUnreadable = true;
            LOG_WARN(LogAreaID::Server, "The stored scoreboard is unreadable: kept as is, not saved this run");
        }
        return;
    }
    try {
        mScoreboard.load(saved);
    } catch (const std::exception &exception) {
        mScoreboard.clear();
        mScoreboardUnreadable = true;
        LOG_WARN(LogAreaID::Server, "Malformed scoreboard data, kept as is and not saved this run: %s",
                 exception.what());
    }
}

void ServerNetworkHandler::saveScoreboard(bool checked) {
    Level &overworld = mWorlds.getDefault().getOverworld();
    if (!overworld.isStorageOpen() || mScoreboardUnreadable)
        return;
    if (!overworld.saveSavedData(Scoreboard::STORAGE_KEY, mScoreboard.save(), false) && checked)
        throw std::runtime_error("Could not save the scoreboard");
}

void ServerNetworkHandler::updateScoreTags() {
    mState->mScoreTags.update(*this);
}

void ServerNetworkHandler::sendScoreboard(ServerPlayer &player) {
    if (mNetworkHandler == nullptr)
        return;

    // before the others see the player: the packet that adds it carries the text
    player.setScoreTag(ScoreTags::textOf(mScoreboard, player));

    SetScoreboardIdentityPacket identities;
    identities.mAction = SetScoreboardIdentityPacket::Action::Add;
    for (const ScoreboardIdentity &identity: mScoreboard.getIdentities()) {
        if (identity.mType != ScoreboardIdentityType::Player)
            continue;
        ScoreboardIdentityEntry entry;
        entry.mScoreboardId = identity.mId;
        entry.mPlayerId = identity.mActorId;
        identities.mEntries.push_back(entry);
    }
    if (!identities.mEntries.empty())
        mNetworkHandler->send(player.getNetworkIdentifier(), identities, mCodecContext);

    PlayerScoreboard &personal = player.getPersonalScoreboard();
    if (personal.active())
        personal.sync(*this, player);
    for (const ScoreboardDisplay &display: mScoreboard.getDisplays()) {
        if (personal.active() && display.mSlot == Scoreboard::SLOT_SIDEBAR)
            continue;
        const ScoreboardObjective *objective = mScoreboard.getObjective(display.mObjective);
        if (objective == nullptr)
            continue;
        mNetworkHandler->send(player.getNetworkIdentifier(),
                              displayPacket(display.mSlot, objective, display.mSortOrder), mCodecContext);
        if (!objective->mScores.empty())
            mNetworkHandler->send(player.getNetworkIdentifier(), scoresPacket(*this, *objective), mCodecContext);
    }
}

void ServerNetworkHandler::restoreScoreboardSidebar(ServerPlayer &player) {
    const ScoreboardDisplay *display = mScoreboard.getDisplay(Scoreboard::SLOT_SIDEBAR);
    const ScoreboardObjective *objective = display == nullptr ? nullptr : mScoreboard.getObjective(display->mObjective);
    const auto order = display == nullptr ? ObjectiveSortOrder::Descending : display->mSortOrder;
    sendPacketTo(player.getNetworkIdentifier(), displayPacket(Scoreboard::SLOT_SIDEBAR, objective, order));
    if (objective != nullptr && !objective->mScores.empty())
        sendPacketTo(player.getNetworkIdentifier(), scoresPacket(*this, *objective));
}

std::string ServerNetworkHandler::getScoreboardName(const ScoreboardIdentity &identity, bool script) {
    if (identity.mType == ScoreboardIdentityType::FakePlayer)
        return identity.mFakeName;
    // the loaded actor's name string, empty otherwise
    std::string name;
    if (Actor *actor = findScoreboardActor(identity)) {
        const ServerActor *entity = dynamic_cast<const ServerActor *>(actor);
        name = entity != nullptr ? entity->getNameTag() : actor->getName();
    }
    // the client translates a leading %: the game's own string
    if (name.empty() && !script)
        return "%commands.scoreboard.players.offlinePlayerName";
    return name;
}

Actor *ServerNetworkHandler::findScoreboardActor(const ScoreboardIdentity &identity) {
    if (identity.mType == ScoreboardIdentityType::Player) {
        for (auto &entry: mPlayers) {
            if (entry.second.getUniqueId() == identity.mActorId && entry.second.isSpawned())
                return &entry.second;
        }
        return nullptr;
    }
    if (identity.mType != ScoreboardIdentityType::Entity)
        return nullptr;
    if (ServerActor *actor = getActor(identity.mActorId))
        return actor->isDead() ? nullptr : actor;
    return getItemEntity(identity.mActorId);
}

const ScoreboardIdentity *ServerNetworkHandler::findScoreboardIdentity(const Actor &actor) const {
    return mScoreboard.findActor(actor.getUniqueId());
}

int64_t ServerNetworkHandler::createScoreboardIdentity(const Actor &actor) {
    return mScoreboard.createActor(actor.getUniqueId(), dynamic_cast<const ServerPlayer *>(&actor) != nullptr).mId;
}
