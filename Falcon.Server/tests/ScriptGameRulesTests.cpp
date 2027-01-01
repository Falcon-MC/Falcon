#include "Core/Json/Json.h"
#include "Network/ServerNetworkHandler.h"
#include "Scripting/BehaviorPackManager.h"
#include "Scripting/ScriptEngine.h"
#include "Server/Commands/GameRuleCommand.h"
#include "Server/ServerPaths.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "World/Level/GameRules.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "World/Level/WorldManager.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

class ServerTickProbe {
public:
    static void runMainThreadTasks(ServerNetworkHandler &owner) {
        std::vector<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(owner.mMainThreadTaskMutex);
            tasks.swap(owner.mMainThreadTasks);
        }
        for (const std::function<void()> &task: tasks)
            task();
    }
};

namespace {
    void require(bool condition, const std::string &message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void writeFile(const std::filesystem::path &path, const std::string &contents) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    }

    // changes every rule of the stable GameRules class once the world loads
    const char *const RULES = R"JS(
import { GameRule, LocationInUnloadedChunkError, system, world } from "@minecraft/server";

const names = Object.values(GameRule);
const wrong = [];
const events = [];
let loads = 0;
let kept;

world.afterEvents.gameRuleChange.subscribe((event) => {
    events.push(event.rule);
    if (event.value !== world.gameRules[event.rule])
        wrong.push("event " + event.rule);
});
world.afterEvents.worldLoad.subscribe(() => {
    loads++;
    for (const name of names) {
        const value = world.gameRules[name];
        const wanted = typeof value === "boolean" ? !value : value > 0 ? value - 1 : value + 1;
        world.gameRules[name] = wanted;
        if (world.gameRules[name] !== wanted)
            wrong.push(name);
    }
});
system.afterEvents.scriptEventReceive.subscribe((event) => {
    if (event.id === "rules:keep") {
        kept = world.getAllPlayers()[0].dimension;
        return;
    }
    if (event.id === "rules:kept") {
        let read = "read";
        try {
            kept.heightRange;
        } catch (error) {
            read = error instanceof LocationInUnloadedChunkError ? "unloaded" : String(error);
        }
        world.setDynamicProperty("kept", read);
        return;
    }
    world.setDynamicProperty("rules", JSON.stringify({ loads: String(loads), wrong: wrong.join(","),
        names: names.join(","), events: events.join(",") }));
});
)JS";

    std::string text(const json::Value &values, const char *key) {
        const json::Value *value = values.get(key);
        require(value != nullptr && value->isString(), std::string("missing result ") + key);
        return value->string();
    }

    std::set<std::string> lowercaseNames(const std::string &list) {
        std::set<std::string> names;
        std::istringstream stream(list);
        for (std::string name; std::getline(stream, name, ',');) {
            std::transform(name.begin(), name.end(), name.begin(),
                           [](unsigned char character) { return (char) std::tolower(character); });
            names.insert(name);
        }
        return names;
    }

    // the rules the script set moved away from their default, the others did not
    void requireScriptRules(World &world, const std::set<std::string> &scripted) {
        const GameRules defaults;
        for (const GameRules::Rule &rule: defaults.getRules()) {
            const GameRules::Rule *actual = world.getOverworld().getGameRules().find(rule.mName);
            const bool changed = actual->mBoolValue != rule.mBoolValue || actual->mIntValue != rule.mIntValue;
            require(changed == (scripted.count(rule.mName) != 0),
                    world.getName() + (changed ? " changed " : " kept ") + rule.mName);
        }
    }

    // the client completes true and false after a boolean rule, and asks for a number after the others
    void requireCommandTypes(ServerNetworkHandler &owner) {
        const std::vector<CommandOverloadData> overloads = GameRuleCommand(owner).getOverloads();
        require(overloads.size() == 3 && overloads[0].mParameters.empty(), "/gamerule alone is not an overload");

        const std::vector<CommandParamData> &boolean = overloads[1].mParameters;
        const std::vector<std::string> &booleanRules = boolean.at(0).mEnumData.mValues;
        require(boolean[0].mEnumData.mName == "BoolGameRule" && boolean.at(1).mEnumData.mName == "Boolean"
                        && boolean[1].mOptional,
                "a boolean rule does not take a Boolean");
        const std::vector<CommandParamData> &number = overloads[2].mParameters;
        const std::vector<std::string> &numberRules = number.at(0).mEnumData.mValues;
        require(number[0].mEnumData.mName == "IntGameRule" && !number.at(1).mHasEnumData && number[1].mOptional,
                "a number rule does not take a number");

        const auto holds = [](const std::vector<std::string> &rules, const char *name) {
            return std::find(rules.begin(), rules.end(), name) != rules.end();
        };
        require(holds(booleanRules, "pvp") && !holds(numberRules, "pvp") && holds(numberRules, "randomtickspeed")
                        && !holds(booleanRules, "randomtickspeed"),
                "a rule is listed under the wrong type");
    }

    void run(const std::filesystem::path &directory) {
        const std::filesystem::path pack = directory / "packs" / "rules";
        writeFile(pack / "manifest.json",
                  "{\"format_version\": 2, \"header\": {\"name\": \"rules\", \"uuid\": "
                  "\"00000000-0000-4000-8000-720000000001\", \"version\": [1, 0, 0], \"min_engine_version\": [1, 21, "
                  "0]}, \"modules\": [{\"type\": \"script\", \"language\": \"javascript\", \"uuid\": "
                  "\"00000000-0000-4000-9000-720000000001\", \"entry\": \"scripts/main.js\", \"version\": [1, 0, 0]}], "
                  "\"dependencies\": [{\"module_name\": \"@minecraft/server\", \"version\": \"2.12.0\"}]}\n");
        writeFile(pack / "scripts" / "main.js", RULES);

        std::set<std::string> scripted;
        {
            ServerNetworkHandler owner("Script game rules", "", 1);
            World *second = owner.loadWorld("Second", true, 1);
            require(second != nullptr, "could not open the second world");

            const NetworkIdentifier id("script-game-rules", 1);
            ServerPlayer &player = owner.getPlayers().try_emplace(id, id, 1001).first->second;
            player.moveToLevel(second->getOverworld());
            size_t sent = 0;
            owner.getNetworkHandler().setSendHook(
                    [&sent](const std::vector<NetworkIdentifier> &, MinecraftPacketIds packet) {
                        sent += packet == MinecraftPacketIds::GameRulesChanged ? 1 : 0;
                        return false;
                    });

            ScriptEngine &engine = owner.getScriptEngine();
            engine.bindHost(owner);
            BehaviorPackManager manager;
            manager.discover((directory / "packs").string());
            require(engine.loadPacks(manager.getPacks()) == 1, "the rules pack did not start");
            engine.startup();
            engine.emitScriptEvent("rules:report", "");

            const auto report = owner.getWorldDynamicProperties().find("rules");
            require(report != owner.getWorldDynamicProperties().end(), "the rules pack never reported");
            const std::unique_ptr<json::Value> result = json::parse(report->second.mString);
            require(result != nullptr && result->isObject(), "the rules pack wrote no JSON");
            require(text(*result, "loads") == "1", "worldLoad fired " + text(*result, "loads") + " times");
            require(text(*result, "wrong").empty(), "rules not read back: " + text(*result, "wrong"));
            require(text(*result, "events") == text(*result, "names"),
                    "gameRuleChange fired for: " + text(*result, "events"));

            scripted = lowercaseNames(text(*result, "names"));
            require(scripted.size() == 37, "2.12.0 has 37 game rules, not " + std::to_string(scripted.size()));
            requireScriptRules(owner.getWorlds().getDefault(), scripted);
            requireScriptRules(*second, scripted);
            require(sent == scripted.size(), "a player of the second world got " + std::to_string(sent) + " changes");

            World *later = owner.loadWorld("Later", true, 2);
            require(later != nullptr, "could not open the later world");
            requireScriptRules(*later, scripted);

            // a command or a plugin still changes one world only
            require(owner.changeGameRule(*later, "pvp", "true"), "pvp was not changed");
            require(later->getOverworld().getGameRules().getBool("pvp"), "pvp stayed off");
            require(!second->getOverworld().getGameRules().getBool("pvp"), "pvp changed in another world");

            requireCommandTypes(owner);

            // a dimension a script kept does not turn into the default world's once its own is unloaded
            player.setLoginState(ServerPlayer::LoginState::Spawned);
            player.moveToLevel(later->getOverworld());
            engine.emitScriptEvent("rules:keep", "");
            player.moveToLevel(second->getOverworld());
            std::string error;
            require(owner.unloadWorld("Later", error), "could not unload the later world: " + error);
            ServerTickProbe::runMainThreadTasks(owner);
            require(owner.getWorlds().find("Later") == nullptr, "the later world stayed loaded");
            engine.emitScriptEvent("rules:kept", "");
            const auto kept = owner.getWorldDynamicProperties().find("kept");
            require(kept != owner.getWorldDynamicProperties().end() && kept->second.mString == "unloaded",
                    "a dimension of an unloaded world gave: "
                            + (kept == owner.getWorldDynamicProperties().end() ? std::string() : kept->second.mString));

            engine.shutdown();
            owner.getNetworkHandler().setSendHook(nullptr);
        }

        ServerNetworkHandler reopened("Script game rules without scripts", "", 1);
        World *second = reopened.loadWorld("Second", false, 1);
        require(second != nullptr, "could not reopen the second world");
        requireScriptRules(*second, scripted);
    }
}

int main() {
    const auto originalRoot = ServerPaths::getRoot();
    const auto directory = std::filesystem::temp_directory_path()
                           / ("falcon-script-game-rules-"
                              + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int result = 0;
    try {
        std::filesystem::create_directories(directory);
        ServerPaths::setRoot(directory);
        run(directory);
        std::cout << "script game rule checks passed\n";
    } catch (const std::exception &error) {
        std::cerr << "Script game rule regression failed: " << error.what() << '\n';
        result = 1;
    }
    ServerPaths::setRoot(originalRoot);
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    return result;
}
