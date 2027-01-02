#include "Core/NBT/NbtIo.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginApiGuard.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/RemoveObjectivePacket.h"
#include "Protocol/Packets/SetActorDataPacket.h"
#include "Protocol/Packets/SetDisplayObjectivePacket.h"
#include "Protocol/Packets/SetScorePacket.h"
#include "Protocol/Packets/SetScoreboardIdentityPacket.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Actor/ActorFlags.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/Storage/LevelStorage.h"
#include "World/Level/WorldManager.h"
#include "World/Scores/Scoreboard.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    struct Line {
        std::string mKey;
        std::vector<std::string> mParameters;
    };

    // a console that keeps what the command answered
    class RecordingOrigin : public CommandOrigin {
    public:
        std::string getSenderName() const override {
            return "Test";
        }

        bool isPlayer() const override {
            return false;
        }

        ServerPlayer *asPlayer() override {
            return nullptr;
        }

        void sendMessage(const std::string &message) override {
            mLines.push_back(Line{message, {}});
        }

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            mLines.push_back(Line{key, parameters});
        }

        CommandPermission getCommandPermission() const override {
            return CommandPermission::Owner;
        }

        const Line &last() const {
            require(!mLines.empty(), "the command answered nothing");
            return mLines.back();
        }

        std::vector<Line> mLines;
    };

    std::string joined(const std::vector<std::string> &values) {
        std::string text;
        for (const std::string &value: values)
            text += (text.empty() ? "" : ",") + value;
        return text;
    }

    void expectLine(const RecordingOrigin &origin, const std::string &key, const std::string &parameters) {
        const Line &line = origin.last();
        require(line.mKey == key && joined(line.mParameters) == parameters,
                "expected " + key + "(" + parameters + "), got " + line.mKey + "(" + joined(line.mParameters) + ")");
    }

    void testModel() {
        Scoreboard board;
        int added = 0, removed = 0;
        Scoreboard::Listener listener;
        listener.mIdentityChanged = [&](const ScoreboardIdentity &, bool isAdded) { (isAdded ? added : removed)++; };
        board.setListener(listener);

        ScoreboardObjective *kills = board.addObjective("kills", "Kills");
        require(kills != nullptr && kills->mCriteria == "dummy", "objective not added");
        require(board.addObjective("kills", "") == nullptr, "a taken name was accepted");
        require(board.addObjective("money", "")->mDisplayName == "money", "the display name does not default");

        const int64_t steve = board.createFakePlayer("Steve").mId;
        const int64_t mob = board.createActor(-42, false).mId;
        const int64_t player = board.createActor(7, true).mId;
        require(board.createFakePlayer("Steve").mId == steve && steve != mob && mob != player && added == 3,
                "identities are not unique per participant");
        board.setScore(*kills, steve, 3);
        board.setScore(*kills, mob, -1);
        board.setScore(*kills, player, 9);
        require(*kills->find(steve) == 3 && board.findActor(-42)->mType == ScoreboardIdentityType::Entity,
                "scores not kept");

        board.setDisplay(Scoreboard::SLOT_SIDEBAR, *kills, ObjectiveSortOrder::Ascending);
        require(board.isDisplayed("kills") && board.getDisplay("sidebar")->mSortOrder == ObjectiveSortOrder::Ascending,
                "the display slot was not set");
        require(board.clearDisplay("sidebar") == "kills" && !board.isDisplayed("kills"), "the slot was not cleared");

        require(board.resetScore(*kills, mob) && board.findIdentity(mob) == nullptr && removed == 1,
                "an identity without scores was kept");
        board.setDisplay(Scoreboard::SLOT_LIST, *kills, ObjectiveSortOrder::Descending);
        require(board.removeObjective("kills") && board.getDisplay("list") == nullptr && board.getIdentities().empty(),
                "removing an objective left its display or participants");
        require(!board.removeObjective("kills"), "a missing objective was removed");

        // a new objective of a removed name is another objective
        ScoreboardObjective *again = board.addObjective("kills", "");
        require(again->mSerial != 0 && again->mSerial != board.getObjective("money")->mSerial, "serials repeat");
    }

    void testPersistence(const std::filesystem::path &directory) {
        Scoreboard board;
        ScoreboardObjective *kills = board.addObjective("kills", "Kills");
        board.addObjective("empty", "Nothing");
        const int64_t fake = board.createFakePlayer("#global").mId;
        const int64_t entity = board.createActor(-4294967295LL, false).mId;
        const int64_t player = board.createActor(12345, true).mId;
        board.setScore(*kills, fake, 100);
        board.setScore(*kills, entity, -7);
        board.setScore(*kills, player, 2147483647);
        board.setDisplay(Scoreboard::SLOT_BELOW_NAME, *kills, ObjectiveSortOrder::Descending);
        board.setDisplay(Scoreboard::SLOT_SIDEBAR, *kills, ObjectiveSortOrder::Ascending);

        {
            LevelStorage storage;
            require(storage.open(directory.string(), "Scores"), "could not create the world storage");
            require(storage.saveSavedData(Scoreboard::STORAGE_KEY, board.save(), false), "could not save");
        }

        Tag saved;
        {
            LevelStorage storage;
            require(storage.open(directory.string(), "Scores"), "could not reopen the world storage");
            require(storage.loadSavedData(Scoreboard::STORAGE_KEY, saved, false), "the scoreboard key is missing");
        }
        require(saved.get("data") == nullptr && saved.get("Objectives") != nullptr
                        && saved.get("Entries")->getList().size() == 3
                        && saved.get("DisplayObjectives")->getList().size() == 2
                        && saved.getLong("LastUniqueID") == player,
                "the saved root is not the game's layout");
        const Tag &firstEntry = saved.get("Entries")->getList()[0];
        require(firstEntry.getByte("IdentityType") == 3 && firstEntry.getString("FakePlayerName") == "#global",
                "a fake player entry is not saved by name");
        require(saved.get("Entries")->getList()[1].getLong("EntityID") == -4294967295LL
                        && saved.get("Entries")->getList()[2].getLong("PlayerId") == 12345,
                "actor entries lost their ids");

        Scoreboard loaded;
        loaded.load(saved);
        const ScoreboardObjective *back = loaded.getObjective("kills");
        require(back != nullptr && back->mDisplayName == "Kills" && back->mScores.size() == 3, "objective not loaded");
        require(*back->find(loaded.findFakePlayer("#global")->mId) == 100
                        && *back->find(loaded.findActor(-4294967295LL)->mId) == -7
                        && *back->find(loaded.findActor(12345)->mId) == 2147483647,
                "scores not loaded");
        require(loaded.getObjective("empty") != nullptr, "an objective without scores was dropped");
        require(loaded.getDisplay("belowname")->mObjective == "kills"
                        && loaded.getDisplay("sidebar")->mSortOrder == ObjectiveSortOrder::Ascending,
                "display slots not loaded");
        // ids keep growing past the saved ones
        require(loaded.createFakePlayer("new").mId == player + 1, "LastUniqueID was not restored");
        require(loaded.save() != saved, "the reloaded board did not change after a new identity");

        Tag imported = saved;
        Tag negative = Tag::ofCompound();
        negative.putByte("IdentityType", (int8_t) ScoreboardIdentityType::FakePlayer);
        negative.putLong("ScoreboardId", -2);
        negative.putString("FakePlayerName", "Imported");
        imported.get("Entries")->addToList(std::move(negative));
        Tag extra = Tag::ofCompound();
        extra.putString("Name", "imported");
        Tag scores = Tag::ofList(Tag::Type::Compound);
        Tag row = Tag::ofCompound();
        row.putLong("ScoreboardId", -2);
        row.putInt("Score", 1);
        scores.addToList(std::move(row));
        extra.put("Scores", std::move(scores));
        imported.get("Objectives")->addToList(std::move(extra));
        loaded.load(imported);
        const Tag before = loaded.save();
        require(loaded.findIdentity(-2) != nullptr && loaded.personalRowId(0) != -2
                        && loaded.personalRowId(0) != loaded.personalRowId(1) && loaded.save() == before,
                "private row ids collided with an imported participant or changed the save");

        // a broken entry is skipped, never thrown
        Tag broken = Tag::ofCompound();
        broken.putString("Objectives", "nope");
        Scoreboard tolerant;
        tolerant.load(broken);
        require(tolerant.getObjectives().empty(), "a malformed save produced objectives");
    }

    template <typename T>
    std::vector<T> decoded(ServerNetworkHandler &owner,
                           const std::vector<std::pair<MinecraftPacketIds, std::string>> &sent, MinecraftPacketIds id) {
        std::vector<T> packets;
        for (const auto &packet: sent) {
            if (packet.first != id)
                continue;
            ReadOnlyBinaryStream body(packet.second);
            T value;
            value.readHeader(body);
            value.read(body, owner.getCodecContext());
            packets.push_back(value);
        }
        return packets;
    }

    void testPersonalSidebars() {
        using Packets = std::vector<std::pair<MinecraftPacketIds, std::string>>;
        Packets alexPackets, samPackets;
        ServerNetworkHandler owner("Personal scoreboards", "", 2);
        require(owner.isTransportReady(), "the test server has no network handler to observe");
        const FalconServerApi &api = PluginServerApi::get();
        const NetworkIdentifier alexId("Alex", 301), samId("Sam", 302);
        const auto join = [&](const NetworkIdentifier &id, uint64_t runtime) {
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, runtime).first->second;
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            return reinterpret_cast<FalconPlayer *>(&player);
        };
        FalconPlayer *alex = join(alexId, 301);
        FalconPlayer *sam = join(samId, 302);
        owner.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &id, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            auto &out = id == alexId ? alexPackets : samPackets;
            out.emplace_back(Packet::peekId(header, sender, client), data);
            return false;
        });
        const auto displays = [&](const Packets &packets) {
            return decoded<SetDisplayObjectivePacket>(owner, packets, MinecraftPacketIds::SetDisplayObjective);
        };
        const auto scores = [&](const Packets &packets) {
            return decoded<SetScorePacket>(owner, packets, MinecraftPacketIds::SetScore);
        };

        LoadedPlugin profile, other;
        const PluginApiGuard::CallScope scope(&profile);
        const char *lines[FALCON_SCOREBOARD_MAX_LINES + 1] = {"Alex", "Coins 5", "", ""};
        const std::string tooLong(FALCON_SCOREBOARD_MAX_TEXT_BYTES + 1, 'a');
        const char *invalid[] = {nullptr, tooLong.c_str()};
        require(!api.playerHasScoreboard(alex) && !api.playerSetScoreboardLine(alex, 0, "Hidden")
                        && !api.playerSendScoreboard(alex, "\xc0\x80", lines, 4)
                        && !api.playerSendScoreboard(alex, "", lines, 4)
                        && !api.playerSendScoreboard(alex, "Stats", nullptr, 1)
                        && !api.playerSendScoreboard(alex, "Stats", invalid, 1)
                        && !api.playerSendScoreboard(alex, "Stats", invalid + 1, 1)
                        && !api.playerSendScoreboard(alex, "Stats", lines, FALCON_SCOREBOARD_MAX_LINES + 1)
                        && !api.playerSendScoreboard(alex, tooLong.c_str(), lines, 4) && alexPackets.empty(),
                "invalid personal sidebar sent packets");
        require(api.playerSendScoreboard(alex, "Stats", lines, 4) && samPackets.empty(),
                "Alex's private data reached another player");
        const auto shown = displays(alexPackets);
        const auto rows = scores(alexPackets);
        require(shown.size() == 1 && shown[0].mDisplayName == "Stats" && shown[0].mDisplaySlot == "sidebar"
                        && shown[0].mSortOrder == (int32_t) ObjectiveSortOrder::Ascending
                        && rows.size() == 1 && rows[0].mInfos.size() == 4,
                "personal display or rows missing");
        const auto &first = rows[0].mInfos;
        require(first[0].mName == "Alex" && first[0].mScore < first[1].mScore && first[1].mName == "Coins 5"
                        && first[2].mScoreboardId != first[3].mScoreboardId
                        && first[0].mObjectiveId == shown[0].mObjectiveId && api.scoreboardObjectiveCount() == 0
                        && owner.getScoreboard().getIdentities().empty() && owner.getScoreboard().getDisplays().empty(),
                "private lines collided or entered the saved scoreboard");

        alexPackets.clear();
        require(api.playerSendScoreboard(alex, "Stats", lines, 4) && alexPackets.empty(),
                "unchanged rows were resent");
        require(api.playerHasScoreboard(alex) && !api.playerHasScoreboard(sam)
                        && !api.playerSetScoreboardLine(alex, 4, "Missing")
                        && !api.playerSetScoreboardLine(alex, UINT32_MAX, "Missing")
                        && !api.playerSetScoreboardLine(alex, 1, nullptr)
                        && !api.playerSetScoreboardLine(alex, 1, tooLong.c_str())
                        && !api.playerSetScoreboardLine(alex, 1, "\xed\xa0\x80")
                        && api.playerSetScoreboardLine(alex, 1, lines[1]) && alexPackets.empty(),
                "invalid or unchanged personal row sent packets");
        {
            const PluginApiGuard::CallScope next(&other);
            require(!api.playerHasScoreboard(alex) && !api.playerSetScoreboardLine(alex, 1, "Other")
                            && alexPackets.empty(), "another plugin overwrote a private row");
        }
        const std::string limit = std::string(FALCON_SCOREBOARD_MAX_TEXT_BYTES - 2, 'x') + "\xc3\xa9";
        require(api.playerSetScoreboardLine(alex, 1, limit.c_str()) && samPackets.empty(),
                "an update at the UTF-8 byte limit was rejected or leaked");
        const auto single = scores(alexPackets);
        require(displays(alexPackets).empty() && single.size() == 2 && single[0].mInfos.size() == 1
                        && single[1].mInfos.size() == 1 && single[0].mInfos[0].mType == ScorerType::Invalid
                        && single[1].mInfos[0].mType == ScorerType::Fake
                        && single[0].mInfos[0].mScoreboardId == first[1].mScoreboardId
                        && single[1].mInfos[0].mScoreboardId == first[1].mScoreboardId
                        && single[1].mInfos[0].mScore == first[1].mScore && single[1].mInfos[0].mName == limit,
                "single-row update changed the display, row identity, order or text");
        alexPackets.clear();
        require(api.playerSetScoreboardLine(alex, 1, limit.c_str()) && alexPackets.empty(),
                "identical personal row was resent");
        lines[1] = "Coins 6";
        require(api.playerSendScoreboard(alex, "Stats", lines, 2) && samPackets.empty(),
                "personal update leaked to another player");
        const auto update = scores(alexPackets);
        require(displays(alexPackets).empty() && update.size() == 2 && update[0].mInfos.size() == 3
                        && update[0].mInfos[0].mType == ScorerType::Invalid && update[1].mInfos.size() == 1
                        && update[1].mInfos[0].mScoreboardId == first[1].mScoreboardId
                        && update[1].mInfos[0].mName == "Coins 6", "replaced or deleted rows went stale");

        alexPackets.clear();
        const auto setTop = [&](int32_t score) {
            const bool set = api.scoreboardSetFakePlayerScore("global", "Top", score);
            owner.flushScoreChanges();
            return set;
        };
        require(api.scoreboardAddObjective("global", "Global") && setTop(7)
                        && api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_SIDEBAR, "global", 0) && setTop(8)
                        && alexPackets.empty() && displays(samPackets).size() == 1 && scores(samPackets).size() == 2,
                "global sidebar overrode a personal one or stopped updating another player");
        samPackets.clear();
        const char *samLines[] = {"Sam"};
        require(api.playerSendScoreboard(sam, "Profile", samLines, 1) && alexPackets.empty(),
                "a second personal sidebar changed the first");
        samPackets.clear();
        require(api.playerRemoveScoreboard(alex) && !api.playerHasScoreboard(alex)
                        && !api.playerRemoveScoreboard(alex) && samPackets.empty(),
                "clearing Alex's sidebar changed Sam's");
        const auto restored = displays(alexPackets);
        const auto restoredRows = scores(alexPackets);
        const auto removed = decoded<RemoveObjectivePacket>(owner, alexPackets, MinecraftPacketIds::RemoveObjective);
        require(removed.size() == 1 && removed[0].mObjectiveId == shown[0].mObjectiveId
                        && restored.size() == 1 && restored[0].mObjectiveId == "global"
                        && restoredRows.size() == 1 && restoredRows[0].mInfos.size() == 1
                        && restoredRows[0].mInfos[0].mScore == 8, "latest global sidebar was not restored");

        require(api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_LIST, "global", 0) && displays(samPackets).size() == 1,
                "a personal sidebar hid the list");
        samPackets.clear();
        require(setTop(9) && scores(samPackets).size() == 1,
                "a shared objective no longer updated in the list");
        samPackets.clear();
        const std::string wireName = shown[0].mObjectiveId;
        require(api.scoreboardAddObjective(wireName.c_str(), "Names")
                        && api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_BELOW_NAME, wireName.c_str(), 0),
                "a private sidebar reserved a shared objective name");
        const auto moved = displays(samPackets);
        require(moved.size() == 2 && moved[0].mDisplayName == "Profile" && moved[0].mObjectiveId != wireName
                        && moved[1].mDisplaySlot == Scoreboard::SLOT_BELOW_NAME && moved[1].mObjectiveId == wireName,
                "a new shared objective collided with the private sidebar");
        samPackets.clear();
        require(api.scoreboardSetDisplay(FALCON_DISPLAY_SLOT_SIDEBAR, nullptr, 0) && samPackets.empty(),
                "clearing the global sidebar hid a personal one");
        {
            const PluginApiGuard::CallScope next(&other);
            require(!api.playerRemoveScoreboard(sam) && api.playerSendScoreboard(sam, "New", samLines, 1),
                    "another plugin removed the sidebar or could not replace it");
        }
        samPackets.clear();
        PluginServerApi::releasePlugin(profile);
        require(samPackets.empty(), "the previous plugin took back its replacement's sidebar");
        PluginServerApi::releasePlugin(other);
        const auto cleared = displays(samPackets);
        require(cleared.size() == 1 && cleared[0].mObjectiveId.empty(), "plugin shutdown left a private sidebar");

        require(api.playerSendScoreboard(alex, "Stats", lines, 2), "sidebar before disconnect failed");
        owner.erasePlayer(alexId);
        alex = join(alexId, 303);
        require(!api.playerRemoveScoreboard(alex), "reconnecting inherited a previous session's sidebar");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void testScoreChanges() {
        static constexpr int PLAYERS = 3;
        static constexpr int SCORES = 50;
        ServerNetworkHandler owner("Score changes", "", PLAYERS);
        require(owner.isTransportReady(), "the test server has no network handler to observe");
        for (int index = 0; index < PLAYERS; index++) {
            const NetworkIdentifier id("Player" + std::to_string(index), (uint16_t) (401 + index));
            owner.getPlayers().try_emplace(id, id, 401 + index).first->second.setLoginState(
                    ServerPlayer::LoginState::Spawned);
        }
        std::vector<std::pair<MinecraftPacketIds, std::string>> sent;
        owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            sent.emplace_back(Packet::peekId(header, sender, client), data);
            return false;
        });
        const auto scores = [&] { return decoded<SetScorePacket>(owner, sent, MinecraftPacketIds::SetScore); };

        Scoreboard &board = owner.getScoreboard();
        ScoreboardObjective *health = board.addObjective("health", "");
        board.setDisplay(Scoreboard::SLOT_BELOW_NAME, *health, ObjectiveSortOrder::Descending);
        std::vector<int64_t> ids;
        for (int index = 0; index < SCORES; index++)
            ids.push_back(board.createFakePlayer("Fake" + std::to_string(index)).mId);
        sent.clear();
        for (int32_t score: {20, 19}) {
            for (int64_t id: ids)
                board.setScore(*health, id, score);
        }
        require(sent.empty(), "a score did not wait for the others");
        owner.flushScoreChanges();
        const auto grouped = scores();
        require(grouped.size() == PLAYERS && grouped[0].mInfos.size() == SCORES,
                "the changes of an objective are not one packet for each player");
        for (const ScoreInfoEntry &info: grouped[0].mInfos)
            require(info.mScore == 19, "an older score was sent");
        sent.clear();
        owner.flushScoreChanges();
        require(sent.empty(), "the same changes were sent twice");

        board.setScore(*health, ids[0], 5);
        require(board.resetScore(*health, ids[0]), "the score was not reset");
        const auto removed = scores();
        require(removed.size() == 2 * PLAYERS && removed.front().mInfos[0].mType == ScorerType::Fake
                        && removed.back().mInfos[0].mType == ScorerType::Invalid,
                "a change was left behind the removal of its score");
        sent.clear();
        board.setScore(*health, ids[1], 6);
        require(board.removeObjective("health") && sent.size() == 2 * PLAYERS
                        && sent.back().first == MinecraftPacketIds::RemoveObjective,
                "a change was left behind the removal of its objective");
        sent.clear();
        owner.flushScoreChanges();
        require(sent.empty(), "a removed objective came back");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    // what the official server sends under a name, seen with two clients
    void testScoreTags() {
        static constexpr int64_t ALEX = 42, MOB = -7;
        ServerNetworkHandler owner("Score tags", "", 1);
        require(owner.isTransportReady(), "the test server has no network handler to observe");
        const NetworkIdentifier id("Alex", 501);
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 501).first->second;
        player.setUniqueId(ALEX);
        player.moveToLevel(owner.getWorlds().getDefault().getOverworld());
        player.setLoginState(ServerPlayer::LoginState::Spawned);
        std::vector<std::pair<MinecraftPacketIds, std::string>> sent;
        owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            sent.emplace_back(Packet::peekId(header, sender, client), data);
            return false;
        });
        const auto expectTags = [&](const std::vector<std::string> &expected, const std::string &when) {
            sent.clear();
            owner.updateScoreTags();
            std::vector<std::string> tags;
            for (const auto &packet: decoded<SetActorDataPacket>(owner, sent, MinecraftPacketIds::SetActorData)) {
                for (const EntityDataEntry &entry: packet.mMetadata.mEntries) {
                    require(packet.mRuntimeActorId == 501 && entry.mId == ActorFlags::SCORE_TAG_DATA_ID,
                            "other data went out with the score");
                    tags.push_back(entry.mStringValue);
                }
            }
            require(tags == expected, when + ": got [" + joined(tags) + "]");
        };

        Scoreboard &board = owner.getScoreboard();
        ScoreboardObjective *health = board.addObjective("health", "HP");
        const int64_t alex = board.createActor(ALEX, true).mId;
        const int64_t mob = board.createActor(MOB, false).mId;
        board.setScore(*health, alex, 20);
        expectTags({}, "an objective nobody displays");
        board.setDisplay(Scoreboard::SLOT_SIDEBAR, *health, ObjectiveSortOrder::Descending);
        expectTags({}, "an objective only in the sidebar");
        board.setDisplay(Scoreboard::SLOT_BELOW_NAME, *health, ObjectiveSortOrder::Descending);
        expectTags({"20 HP"}, "an objective put below the names");
        board.setScore(*health, alex, 20);
        board.setScore(*health, mob, 7);
        expectTags({}, "the same score, and the one of an entity");
        board.setScore(*health, alex, 0);
        expectTags({"0 HP"}, "a score of 0");

        ScoreboardObjective *kills = board.addObjective("kills", "Kills");
        board.setScore(*kills, alex, 3);
        board.setDisplay(Scoreboard::SLOT_BELOW_NAME, *kills, ObjectiveSortOrder::Descending);
        expectTags({"3 Kills"}, "another objective below the names");
        board.resetScore(*kills, alex);
        expectTags({""}, "a score reset");
        board.setScore(*kills, alex, 4);
        expectTags({"4 Kills"}, "a score given again");
        player.setScoreTag("");
        owner.sendScoreboard(player);
        require(player.getScoreTag() == "4 Kills", "a player joining has no text until its score changes");
        board.removeObjective("kills");
        expectTags({""}, "the objective removed");
        owner.getNetworkHandler().setOutboundFilter(nullptr);
    }

    void testServer() {
        ServerNetworkHandler owner("Scoreboard", "", 2);
        require(owner.isTransportReady(), "the test server has no network handler to observe");
        NetworkIdentifier id;
        ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 2001).first->second;
        player.setName("Alex");
        player.setUniqueId(555);
        player.moveToLevel(owner.getWorlds().getDefault().getOverworld());
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        std::vector<std::pair<MinecraftPacketIds, std::string>> sent;
        owner.getNetworkHandler().setOutboundFilter([&sent](const NetworkIdentifier &, std::string &data) {
            ReadOnlyBinaryStream header(data);
            unsigned char sender = 0, client = 0;
            sent.emplace_back(Packet::peekId(header, sender, client), data);
            return false;
        });

        RecordingOrigin console;
        CommandMap &commands = owner.getCommands();
        const auto run = [&](const std::string &line) { return commands.dispatch(console, line); };

        require(!run("scoreboard objectives add kills health"), "a criteria other than dummy was accepted");
        expectLine(console, "commands.scoreboard.objectives.add.wrongType", "health");
        require(run("scoreboard objectives add kills dummy \"Kill Count\""), "objectives add failed");
        expectLine(console, "commands.scoreboard.objectives.add.success", "kills");
        require(owner.getScoreboard().getObjective("kills")->mDisplayName == "Kill Count", "display name lost");
        require(!run("scoreboard objectives add kills dummy"), "a taken name was accepted");
        expectLine(console, "commands.scoreboard.objectives.add.alreadyExists", "kills");
        require(run("scoreboard objectives list"), "objectives list failed");
        expectLine(console, "commands.scoreboard.objectives.list.entry", "kills,Kill Count,dummy");

        require(run("scoreboard players set Alex kills 5"), "players set on a player failed");
        expectLine(console, "commands.scoreboard.players.set.success", "kills,Alex,5");
        const ScoreboardIdentity *alexIdentity = owner.getScoreboard().findActor(555);
        require(alexIdentity != nullptr && alexIdentity->mType == ScoreboardIdentityType::Player,
                "the player got no player identity");
        // identities move as others are added: keep the id
        const int64_t alex = alexIdentity->mId;
        const auto identities = decoded<SetScoreboardIdentityPacket>(owner, sent,
                                                                     MinecraftPacketIds::SetScoreboardIdentity);
        require(identities.size() == 1 && identities[0].mEntries[0].mPlayerId == 555
                        && identities[0].mAction == SetScoreboardIdentityPacket::Action::Add,
                "no SetScoreboardIdentity for the new player identity");
        require(decoded<SetScorePacket>(owner, sent, MinecraftPacketIds::SetScore).empty(),
                "a score of an objective nobody displays was sent");

        require(run("scoreboard players add \"Fake Name\" kills 3"), "players add on a fake player failed");
        expectLine(console, "commands.scoreboard.players.add.success", "3,kills,Fake Name,3");
        require(run("scoreboard players remove * kills 1"), "players remove on * failed");
        expectLine(console, "commands.scoreboard.players.remove.multiple.success", "1,kills,2");
        require(run("scoreboard players test Alex kills 4 *"), "test in range failed");
        expectLine(console, "commands.scoreboard.players.test.success", "4,4,2147483647");
        require(!run("scoreboard players test Alex kills 5 9"), "test out of range passed");
        expectLine(console, "commands.scoreboard.players.test.failed", "4,5,9");

        require(run("scoreboard players set @a[scores={kills=4}] kills 10"), "a scores selector matched nobody");
        require(*owner.getScoreboard().getObjective("kills")->find(alex) == 10, "the selector set the wrong score");
        require(!run("scoreboard players set @a[scores={kills=..9}] kills 0"), "a scores range matched outside it");
        require(run("scoreboard players set @a[scores={kills=!0..9}] kills 11"), "a negated range failed");

        sent.clear();
        require(run("scoreboard objectives setdisplay sidebar kills ascending"), "setdisplay failed");
        expectLine(console, "commands.scoreboard.objectives.setdisplay.successSet", "sidebar,kills");
        const auto displays = decoded<SetDisplayObjectivePacket>(owner, sent, MinecraftPacketIds::SetDisplayObjective);
        require(displays.size() == 1 && displays[0].mDisplaySlot == "sidebar" && displays[0].mObjectiveId == "kills"
                        && displays[0].mDisplayName == "Kill Count" && displays[0].mSortOrder == 0,
                "SetDisplayObjective does not carry the slot");
        const auto scores = decoded<SetScorePacket>(owner, sent, MinecraftPacketIds::SetScore);
        require(scores.size() == 1 && scores[0].mInfos.size() == 2, "the displayed scores were not sent");
        bool playerSeen = false, fakeSeen = false;
        for (const ScoreInfoEntry &info: scores[0].mInfos) {
            playerSeen = playerSeen || (info.mType == ScorerType::Player && info.mActorId == 555 && info.mScore == 11);
            fakeSeen = fakeSeen || (info.mType == ScorerType::Fake && info.mName == "Fake Name" && info.mScore == 2);
        }
        require(playerSeen && fakeSeen, "SetScore entries are wrong");

        sent.clear();
        require(run("scoreboard objectives add bank dummy"), "second objective failed");
        require(run("scoreboard players set Alex bank 20"), "bank set failed");
        require(run("scoreboard players operation Alex kills += Alex bank"), "operation failed");
        expectLine(console, "commands.scoreboard.players.operation.success", "kills,1");
        require(*owner.getScoreboard().getObjective("kills")->find(alex) == 31, "operation += is wrong");
        require(run("scoreboard players operation Alex kills >< Alex bank"), "swap failed");
        require(*owner.getScoreboard().getObjective("kills")->find(alex) == 20
                        && *owner.getScoreboard().getObjective("bank")->find(alex) == 31,
                "operation >< did not swap");
        require(!run("scoreboard players operation Alex kills ** Alex bank"), "an unknown operation was accepted");
        expectLine(console, "commands.scoreboard.players.operation.invalidOperation", "**");
        require(run("scoreboard players set Alex bank 2147483647"), "max set failed");
        require(!run("scoreboard players add Alex bank 1"), "an overflowing add was accepted");
        require(run("scoreboard players random Alex bank 3 4"), "random failed");
        const int32_t rolled = *owner.getScoreboard().getObjective("bank")->find(alex);
        require(rolled == 3 || rolled == 4, "random left its range");
        require(!run("scoreboard players random Alex bank 3 3"), "random accepted min equal to max");
        expectLine(console, "commands.scoreboard.players.random.invalidRange", "3,3");
        require(!run("scoreboard players random Alex bank 4 3"), "an empty random range was accepted");
        expectLine(console, "commands.scoreboard.players.random.invalidRange", "4,3");
        owner.flushScoreChanges();
        const auto changed = decoded<SetScorePacket>(owner, sent, MinecraftPacketIds::SetScore);
        require(!changed.empty() && changed.back().mInfos[0].mObjectiveId == "kills",
                "a displayed objective's change was not sent");

        // random above left 3 or 4: pin it
        require(run("scoreboard players set Alex bank 3"), "reset before list failed");
        require(run("scoreboard players list Alex"), "players list failed");
        expectLine(console, "commands.scoreboard.players.list.player.entry", "3,bank,bank");
        require(run("scoreboard players reset \"Fake Name\" kills"), "resetscore failed");
        expectLine(console, "commands.scoreboard.players.resetscore.success", "kills,Fake Name");
        require(owner.getScoreboard().findFakePlayer("Fake Name") == nullptr, "a fake player without scores stayed");

        sent.clear();
        require(run("scoreboard objectives setdisplay sidebar"), "clearing a slot failed");
        expectLine(console, "commands.scoreboard.objectives.setdisplay.successCleared", "sidebar");
        const auto cleared = decoded<SetDisplayObjectivePacket>(owner, sent, MinecraftPacketIds::SetDisplayObjective);
        require(cleared.size() == 1 && cleared[0].mDisplaySlot == "sidebar" && cleared[0].mObjectiveId.empty()
                        && cleared[0].mCriteria.empty() && cleared[0].mSortOrder == 0,
                "a cleared slot is not sent like the game");
        require(run("scoreboard players set Alex bank 2147483647"), "max set failed");
        require(!run("scoreboard players remove Alex bank -1")
                        && *owner.getScoreboard().getObjective("bank")->find(alex) == 2147483647,
                "a remove past the int range was accepted");
        require(!run("scoreboard objectives setdisplay feet kills"), "an unknown slot was accepted");
        expectLine(console, "commands.scoreboard.objectives.setdisplay.invalidSlot", "feet");
        require(run("scoreboard objectives remove kills"), "objectives remove failed");
        require(decoded<RemoveObjectivePacket>(owner, sent, MinecraftPacketIds::RemoveObjective).size() == 1,
                "no RemoveObjective was sent");
        require(!run("scoreboard objectives remove kills"), "a removed objective was removed again");
        expectLine(console, "commands.scoreboard.objectiveNotFound", "kills");
        require(run("scoreboard players reset Alex"), "players reset failed");
        expectLine(console, "commands.scoreboard.players.reset.success", "Alex");
        const auto dropped = decoded<SetScoreboardIdentityPacket>(owner, sent,
                                                                  MinecraftPacketIds::SetScoreboardIdentity);
        require(!dropped.empty() && dropped.back().mAction == SetScoreboardIdentityPacket::Action::Remove,
                "the player identity removal was not sent");

        // a joining player gets the slots and their scores
        require(run("scoreboard objectives setdisplay list bank"), "list display failed");
        require(run("scoreboard players set Alex bank 8"), "set before join failed");
        sent.clear();
        owner.sendScoreboard(player);
        require(decoded<SetDisplayObjectivePacket>(owner, sent, MinecraftPacketIds::SetDisplayObjective).size() == 1
                        && decoded<SetScorePacket>(owner, sent, MinecraftPacketIds::SetScore).size() == 1
                        && decoded<SetScoreboardIdentityPacket>(owner, sent, MinecraftPacketIds::SetScoreboardIdentity)
                                           .size()
                                   == 1,
                "the join sync is incomplete");

        require(run("execute if score Alex bank matches 8"), "if score matches failed");
        expectLine(console, "commands.execute.trueCondition", "");
        require(run("execute unless score Alex bank matches 9.."), "unless score with an open range failed");
        require(!run("execute if score Alex bank matches ..7"), "a score outside the range matched");
        expectLine(console, "commands.execute.falseCondition", "if,score");
        require(run("scoreboard players set Other bank 8"), "fake player for compare failed");
        require(run("execute if score Alex bank = Other bank") && run("execute if score Alex bank >= Other bank")
                        && !run("execute if score Alex bank < Other bank"),
                "score comparisons are wrong");
        require(!run("execute if score Nobody bank matches 1"), "a missing participant passed");
        expectLine(console, "commands.execute.ifUnlessScore.targets.empty", "Nobody");
        require(!run("execute if score Alex nope matches 1"), "a missing objective passed");
        expectLine(console, "commands.execute.ifUnlessScore.objectiveNotFound", "nope");
        require(!run("execute if score * bank matches 8"), "several participants passed");
        expectLine(console, "commands.execute.ifUnlessScore.targets.tooMany", "2");
        require(!run("scoreboard players operation * bank += * bank"), "two wildcards were accepted");
        expectLine(console, "commands.scoreboard.noMultiWildcard", "");

        const int64_t alexId = owner.getScoreboard().findActor(555)->mId;
        owner.getNetworkHandler().setOutboundFilter(nullptr);
        owner.getPlayers().clear();
        require(owner.getScoreboardName(*owner.getScoreboard().findIdentity(alexId))
                        == "%commands.scoreboard.players.offlinePlayerName",
                "an offline player is not named like the game");
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-scoreboard-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        testModel();
        testPersistence(directory / "worlds");
        testServer();
        testScoreChanges();
        testScoreTags();
        testPersonalSidebars();
    } catch (const std::exception &error) {
        std::clog << "Scoreboard regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
