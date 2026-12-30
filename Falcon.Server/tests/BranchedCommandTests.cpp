#include "Falcon/Plugin/LoadedPlugin.h"
#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/AvailableCommandsPacket.h"
#include "Server/Commands/BranchedCommand.h"
#include "Server/Commands/CommandLists.h"
#include "Server/Commands/CommandMap.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Item/Item.h"
#include "World/Level/Block/BlockState.h"
#include "World/Level/Chunk/LevelChunk.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

// a parameter type of its own: 30s, 5m or 2h, as seconds
struct TestDuration {
    int64_t mSeconds;
};

template<>
struct CommandArgument<TestDuration> {
    static constexpr std::string_view NAME = "duration";
    static constexpr CommandParamType TYPE = CommandParamType::String;

    static std::optional<TestDuration> read(const CommandInput &input) {
        const std::string &text = input.text();
        const char unit = text.back();
        const int64_t scale = unit == 's' ? 1 : unit == 'm' ? 60 : unit == 'h' ? 3600 : 0;
        const int count = std::atoi(text.c_str());
        if (scale == 0 || count <= 0) {
            input.mSender.sendMessage("not a time: " + text);
            return std::nullopt;
        }
        return TestDuration{count * scale};
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    // the console: runs every command, records what it says
    class RecordingOrigin : public CommandOrigin {
    public:
        explicit RecordingOrigin(Level *level) : mLevel(level) {}

        std::vector<std::string> mOutput;

        std::string getSenderName() const override {
            return "branched-command-test";
        }

        bool isPlayer() const override {
            return false;
        }

        ServerPlayer *asPlayer() override {
            return nullptr;
        }

        void sendMessage(const std::string &message) override {
            mOutput.push_back(message);
        }

        void sendTranslation(const std::string &key, const std::vector<std::string> &parameters) override {
            std::string line = key;
            for (const std::string &parameter: parameters)
                line += "|" + parameter;
            mOutput.push_back(line);
        }

        CommandPermission getCommandPermission() const override {
            return CommandPermission::Internal;
        }

        bool canManageServer() const override {
            return true;
        }

        bool canUseCommandsWithoutCheats() const override {
            return true;
        }

        Level *getLevel() override {
            return mLevel;
        }

        Vector3f getPosition() override {
            return Vector3f(10.5f, 64.0f, -3.5f);
        }

    private:
        Level *mLevel;
    };

    struct Arena {
        ServerNetworkHandler mServer{"Branched commands", "", 1};
        Level &mLevel = mServer.getWorlds().getDefault().getOverworld();

        // "ok " or "no ", then what the sender read
        std::string run(const std::string &line) {
            RecordingOrigin origin(&mLevel);
            std::string answer = mServer.getCommands().dispatch(origin, line) ? "ok" : "no";
            for (const std::string &output: origin.mOutput)
                answer += " " + output;
            return answer;
        }

        void expect(const std::string &line, const std::string &answer) {
            const std::string actual = run(line);
            require(actual == answer, "\"" + line + "\" answered \"" + actual + "\", not \"" + answer + "\"");
        }
    };

    std::string shape(const CommandOverloadData &overload) {
        std::string text;
        for (const CommandParamData &parameter: overload.mParameters) {
            text += (text.empty() ? "" : " ") + parameter.mName + (parameter.mOptional ? "?" : "") + "=";
            if (!parameter.mHasEnumData) {
                text += std::to_string((int) parameter.mType);
                continue;
            }
            text += parameter.mEnumData.mName;
            if (parameter.mEnumData.mValues.size() < 10) {
                for (const std::string &value: parameter.mEnumData.mValues)
                    text += ":" + value;
            }
        }
        return text;
    }

    void convertedCommands(Arena &arena, ServerPlayer &player) {
        arena.expect("/tag Robin add vip", "ok commands.tag.add.success.single|vip|Robin");
        arena.expect("/tag @a list", "ok commands.tag.list.single.success|Robin|1|vip");
        arena.expect("/tag Robin remove vip", "ok commands.tag.remove.success.single|vip|Robin");
        arena.expect("/tag Robin remove vip", "no commands.tag.remove.failed");
        arena.expect("/tag Nobody add vip", "no commands.generic.noTargetMatch");
        require(player.getTags().empty(), "the tag stayed");

        arena.expect("/fog Robin push minecraft:fog_hell night",
                     "ok commands.fog.success.push|Robin|night");
        arena.expect("/fog Robin pop night", "ok commands.fog.success.pop|Robin|night");
        arena.expect("/fog Robin remove night", "no commands.fog.invalidUserId|Robin|night");

        arena.expect("/time set 1000", "ok commands.time.set|1000");
        arena.expect("/time add 500", "ok commands.time.added|500");
        arena.expect("/time query daytime", "ok commands.time.query.daytime|1500");
        arena.expect("/time SET Midnight", "ok commands.time.set|18000");
        arena.expect("/time stop", "ok commands.gamerule.success|dodaylightcycle|false");

        arena.expect("/give Robin diamond", "ok commands.give.success|Diamond|1|Robin");
        arena.expect("/give Robin diamond 3 0", "ok commands.give.success|Diamond|3|Robin");
        arena.expect("/effect Robin speed infinite 2 true", "ok commands.effect.success.infinite|speed|2|Robin");
        arena.expect("/effect Robin clear speed", "ok commands.effect.success.removed|speed|Robin");
        arena.expect("/effect Robin saturation 90 1", "ok commands.effect.success|saturation|1|Robin|90");
        arena.expect("/effect Robin saturation 0", "ok commands.effect.success.removed|saturation|Robin");

        arena.expect("/give Robin nosuchitem", "no commands.give.item.notFound|nosuchitem");
    }

    // the error is at the word that does not fit, extra words included
    void refusedLines(Arena &arena) {
        arena.expect("/give Robin diamond 3 0 more", "no commands.generic.syntax|amond 3 0 |more|");
        arena.expect("/give Robin diamond 0", "no commands.generic.syntax|n diamond |0|");
        arena.expect("/time set -5", "no commands.generic.syntax|/time set |-5|");
        arena.expect("/time set noonish", "no commands.generic.syntax|/time set |noonish|");
        arena.expect("/time set", "no commands.generic.syntax|/time set||");
        arena.expect("/tag Robin rename vip", "no commands.generic.syntax|tag Robin |rename| vip");
    }

    void generatedOverloads(Arena &arena) {
        const std::vector<CommandOverloadData> tag = arena.mServer.getCommands().getCommand("tag")->getOverloads();
        require(tag.size() == 3 && shape(tag[0]) == "targets=8 add=tag_add:add name=56"
                        && shape(tag[2]) == "targets=8 list=tag_list:list",
                "the tag overloads are wrong: " + shape(tag[0]));
        const std::vector<CommandOverloadData> give = arena.mServer.getCommands().getCommand("give")->getOverloads();
        require(give.size() == 1 && shape(give[0]) == "player=8 itemName=Item amount?=1 data?=1",
                "the give overload is wrong: " + shape(give[0]));
        const std::vector<CommandOverloadData> time = arena.mServer.getCommands().getCommand("time")->getOverloads();
        require(shape(time[2]) == "set=time_set:set time=time_time:day:night:midnight:noon:sunrise:sunset",
                "the time choices are wrong: " + shape(time[2]));
    }

    struct UsesLeft {
        int mCount;

        bool allows(CommandOrigin &sender, const Command &command) {
            if (mCount-- > 0)
                return true;
            sender.sendMessage("no use left of " + command.getName());
            return false;
        }
    };

    void builder(Arena &arena) {
        auto command = std::make_shared<BranchedCommand>(arena.mServer, "probe", "Probes");
        command->branch("limited <count: int>", [](CommandOrigin &sender, int count) {
                    sender.sendMessage("counted " + std::to_string(count));
                    return true;
                }, UsesLeft{1})
                .branch("<targets: target> add <cooldown: duration> [note: string]",
                        [](CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, TestDuration duration,
                           const std::optional<std::string> &note) {
                            sender.sendMessage(targets[0]->getName() + " " + std::to_string(duration.mSeconds) + " "
                                               + note.value_or("-"));
                            return true;
                        })
                .branch("at <where: block_pos> <what: block>",
                        [](CommandOrigin &sender, const Vector3i &where, const BlockState &what) {
                            sender.sendMessage(std::to_string(where.x) + "," + std::to_string(where.y) + ","
                                               + std::to_string(where.z) + " " + what.mName);
                            return true;
                        })
                .branch("", [](CommandOrigin &sender) {
                    sender.sendMessage("alone");
                    return true;
                });
        arena.mServer.getCommands().registerCommand(command);

        arena.expect("/probe", "ok alone");
        // a refused value does not use the attribute up
        arena.expect("/probe limited 99999999999", "no commands.generic.syntax|e limited |99999999999|");
        arena.expect("/probe limited 5", "ok counted 5");
        arena.expect("/probe limited 5", "no no use left of probe");

        arena.expect("/probe Robin add 5m", "ok Robin 300 -");
        arena.expect("/probe Robin add 2h later", "ok Robin 7200 later");
        arena.expect("/probe Robin add soon", "no not a time: soon");

        arena.expect("/probe at ~1 ~ ~-1 stone", "ok 11,64,-5 minecraft:stone");
        arena.expect("/probe at 1 2 stone", "no commands.generic.syntax|be at 1 2 |stone|");
    }

    void newTypes(Arena &arena) {
        auto command = std::make_shared<BranchedCommand>(arena.mServer, "types", "Types");
        command->branch("speed <value: float>", [](CommandOrigin &sender, float value) {
                    sender.sendMessage(value == 1.5f ? "one and a half" : "another");
                    return true;
                })
                .branch("fly <on: bool>", [](CommandOrigin &sender, bool on) {
                    sender.sendMessage(on ? "flying" : "walking");
                    return true;
                })
                .branch("<targets: target> ban [reason: message]",
                        [](CommandOrigin &sender, const std::vector<ServerPlayer *> &,
                           const std::optional<std::string> &reason) {
                            sender.sendMessage("(" + reason.value_or("none") + ")");
                            return true;
                        });
        arena.mServer.getCommands().registerCommand(command);

        arena.expect("/types speed 1.5", "ok one and a half");
        arena.expect("/types speed fast", "no commands.generic.syntax|pes speed |fast|");
        arena.expect("/types fly TRUE", "ok flying");
        arena.expect("/types fly maybe", "no commands.generic.syntax|types fly |maybe|");
        arena.expect("/types Robin ban", "ok (none)");
        arena.expect("/types Robin ban said  \"no\" at ~~5, twice", "ok (said  \"no\" at ~~5, twice)");
        require(shape(command->getOverloads()[1]) == "fly=types_fly:fly on=Boolean:true:false"
                        && shape(command->getOverloads()[2]) == "targets=8 ban=types_ban:ban reason?=68",
                "the client is shown the new types wrong");
    }

    // a player: what it may run comes from its permissions
    class PlayerOrigin : public RecordingOrigin {
    public:
        PlayerOrigin(Level *level, ServerPlayer &player) : RecordingOrigin(level), mPlayer(player) {}

        ServerPlayer *asPlayer() override {
            return &mPlayer;
        }

        CommandPermission getCommandPermission() const override {
            return mPlayer.getCommandPermission();
        }

    private:
        ServerPlayer &mPlayer;
    };

    void permissions(Arena &arena, ServerPlayer &player) {
        int runs = 0;
        const auto count = [&runs](CommandOrigin &) {
            ++runs;
            return true;
        };
        auto mixed = std::make_shared<BranchedCommand>(arena.mServer, "mixed", "Mixed", Permission{"test.mixed"});
        mixed->branch("open", count)
                .branch("secret <targets: target>", [&runs](CommandOrigin &, const std::vector<ServerPlayer *> &) {
                    ++runs;
                    return true;
                }, Permission{"test.secret"});
        auto staff = std::make_shared<BranchedCommand>(arena.mServer, "staff", "Staff", Permission{"test.mixed"});
        staff->branch("on", count, Permission{"test.staff"}).branch("off", count, Permission{"test.staff"});
        arena.mServer.getCommands().registerCommand(mixed);
        arena.mServer.getCommands().registerCommand(staff);

        std::vector<std::string> lists;
        arena.mServer.getNetworkHandler().setOutboundFilter([&](const NetworkIdentifier &, std::string &bytes) {
            ReadOnlyBinaryStream header(bytes);
            unsigned char sender = 0, recipient = 0;
            if (Packet::peekId(header, sender, recipient) == MinecraftPacketIds::AvailableCommands)
                lists.push_back(bytes);
            return false;
        });
        // the names and overloads shown are looked for in the bytes: the list is longer than the packet reader takes
        const auto next = [&](bool open, bool secret, bool on, const std::string &when) {
            arena.mServer.getCommandLists().tick();
            require(lists.size() == 1, when + ": " + std::to_string(lists.size()) + " lists went out, not one");
            const auto shows = [&](const char *name) { return lists[0].find(name) != std::string::npos; };
            require(shows("mixed_open") == open && shows("mixed_secret") == secret && shows("staff_on") == on
                            && shows("Staff") == on,
                    when + ": the wrong branches were shown");
            lists.clear();
        };
        const auto silent = [&](const std::string &when) {
            arena.mServer.getCommandLists().tick();
            require(lists.empty(), when + ": a list went out for nothing");
        };
        const auto say = [&](const std::string &line) {
            PlayerOrigin origin(&arena.mLevel, player);
            std::string answer = arena.mServer.getCommands().dispatch(origin, line) ? "ok" : "no";
            for (const std::string &output: origin.mOutput)
                answer += " " + output;
            return answer;
        };
        const std::string refusal = "no commands.generic.error.permissions|";

        arena.mServer.getCommandLists().refresh();
        next(false, false, false, "without a node");
        require(say("/mixed open") == refusal + "mixed" && say("/mixed nonsense") == refusal + "mixed" && runs == 0,
                "a hidden command ran or gave itself away");

        LoadedPlugin plugin;
        PluginPermissions &nodes = arena.mServer.getPluginManager().getPermissions();
        nodes.setPermission(plugin, player, "test.mixed", true);
        nodes.setPermission(plugin, player, "test.other", true);
        nodes.setPermission(plugin, player, "test.other", false);
        next(true, false, false, "with the node of the command");
        require(say("/mixed open") == "ok" && runs == 1, "the open branch did not run");
        // refused before the target is looked for
        require(say("/mixed secret Nobody") == refusal + "mixed" && runs == 1, "a hidden branch ran: "
                        + say("/mixed secret Nobody"));
        require(say("/mixed secret") == "no commands.generic.syntax|/mixed |secret|", "an error showed a hidden branch: "
                        + say("/mixed secret"));
        require(say("/staff on") == refusal + "staff", "a command without a branch left ran");
        const auto holds = [&](const std::string &node) { return nodes.hasPermission(player, node); };
        require(mixed->getVisibleUsage(holds) == "/mixed open", "the usage shows a hidden branch");

        nodes.setPermission(plugin, player, "test.other", true);
        silent("a node no command asks for");

        nodes.setPermission(plugin, player, "test.secret", true);
        nodes.setPermission(plugin, player, "test.staff", true);
        next(true, true, true, "with every node");
        require(say("/mixed secret Robin") == "ok" && runs == 2, "the branch did not run with its node");

        nodes.clearPlugin(plugin);
        next(false, false, false, "after the plugin left");

        arena.mServer.setPlayerOpLevel(player, CommandPermission::GameDirectors);
        next(true, true, true, "as an operator");
        arena.mServer.setPlayerOpLevel(player, CommandPermission::Any);
        next(false, false, false, "after deop");
        arena.mServer.setPlayerOpLevel(player, CommandPermission::GameDirectors);
        arena.mServer.setPlayerOpLevel(player, CommandPermission::Any);
        silent("op then deop in one tick");

        require(arena.run("/mixed secret Robin") == "ok", "the console lost a branch");
        require(nodes.updateGroups({"create", "vip"}) && nodes.updateGroups({"set", "vip", "test.*", "true"})
                        && nodes.updateGroups({"default", "vip"}),
                "the group could not be made");
        next(true, true, true, "through the default group");
        require(nodes.updateGroups({"set", "vip", "falcon.command.mixed", "false"}), "the denial was refused");
        next(false, false, true, "with the command denied to the group");
        arena.mServer.getNetworkHandler().setOutboundFilter(nullptr);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
            / ("falcon-branched-commands-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        Arena arena;
        arena.mLevel.insertChunk(LevelChunk(0, 0)).setPopulated(true);
        const NetworkIdentifier id("branched-commands", 4220);
        ServerPlayer &player = arena.mServer.getPlayers().try_emplace(id, id, 4220).first->second;
        player.setName("Robin");
        player.moveToLevel(arena.mLevel);
        player.setLoginState(ServerPlayer::LoginState::Spawned);

        convertedCommands(arena, player);
        refusedLines(arena);
        generatedOverloads(arena);
        builder(arena);
        newTypes(arena);
        permissions(arena, player);
        std::cout << "branched command checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
