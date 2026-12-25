#include "Server/Commands/GameRuleCommand.h"

#include "World/Level/Level.h"
#include "World/Level/World.h"
#include "Network/ServerNetworkHandler.h"

namespace {
    std::string valueOf(const GameRules::Rule &rule) {
        if (rule.mType == GameRuleData::Type::Bool)
            return rule.mBoolValue ? "true" : "false";

        return std::to_string(rule.mIntValue);
    }
}

GameRuleCommand::GameRuleCommand(ServerNetworkHandler &handler)
        : Command("gamerule", "commands.gamerule.description", "/gamerule <rule> [value]"), mHandler(handler) {}

CommandPermission GameRuleCommand::getRequiredPermission() const {
    return CommandPermission::GameDirectors;
}

std::vector<CommandOverloadData> GameRuleCommand::getOverloads() const {
    // one enum a type: the client completes the value by the type of the rule it was given
    std::vector<std::string> boolRules;
    std::vector<std::string> intRules;
    for (const GameRules::Rule &rule: mHandler.getLevel().getGameRules().getRules())
        (rule.mType == GameRuleData::Type::Bool ? boolRules : intRules).push_back(rule.mName);

    CommandOverloadData boolOverload;
    boolOverload.mParameters.push_back(makeEnumParameter("rule", "BoolGameRule", boolRules));
    boolOverload.mParameters.push_back(makeEnumParameter("value", "Boolean", {"true", "false"}, true));

    CommandOverloadData intOverload;
    intOverload.mParameters.push_back(makeEnumParameter("rule", "IntGameRule", intRules));
    intOverload.mParameters.push_back(makeTypedParameter("value", CommandParamType::Int, true));

    return {CommandOverloadData(), boolOverload, intOverload};
}

bool GameRuleCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    World &world = mHandler.getWorldOf(sender.getLevel());
    GameRules &rules = world.getOverworld().getGameRules();

    if (arguments.empty()) {
        std::string names;
        for (const std::string &name: rules.getNames()) {
            if (!names.empty())
                names += ", ";
            names += name;
        }

        sender.sendMessage(names);
        return true;
    }

    const GameRules::Rule *rule = rules.find(arguments[0]);
    if (rule == nullptr) {
        sender.sendTranslation("commands.generic.parameter.invalid", {arguments[0]});
        return false;
    }

    if (arguments.size() < 2) {
        sender.sendMessage(rule->mName + " = " + valueOf(*rule));
        return true;
    }

    if (!mHandler.changeGameRule(world, arguments[0], arguments[1])) {
        sender.sendTranslation("commands.generic.parameter.invalid", {arguments[1]});
        return false;
    }

    rule = rules.find(arguments[0]);
    sender.sendTranslation("commands.gamerule.success", {rule->mName, valueOf(*rule)});
    return true;
}
