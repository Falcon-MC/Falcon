#include "Server/Commands/ControlSchemeCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "Protocol/Types/CameraTypes.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>

namespace {
    // in the order of ControlScheme
    const std::vector<std::string> &schemeNames() {
        static const std::vector<std::string> NAMES = {"locked_player_relative_strafe", "camera_relative",
                                                       "camera_relative_strafe", "player_relative",
                                                       "player_relative_strafe"};
        return NAMES;
    }
}

ControlSchemeCommand::ControlSchemeCommand(ServerNetworkHandler &handler)
        : Command("controlscheme", "commands.controlscheme.description",
                  "/controlscheme <players> <set|clear> [control_scheme]"),
          mHandler(handler) {}

std::vector<CommandOverloadData> ControlSchemeCommand::getOverloads() const {
    CommandOverloadData set;
    set.mParameters.push_back(makePlayerParameter("players"));
    set.mParameters.push_back(makeEnumParameter("set", "CameraControlSchemeSet", {"set"}));
    set.mParameters.push_back(makeEnumParameter("control_scheme", "controlscheme", schemeNames()));

    CommandOverloadData clear;
    clear.mParameters.push_back(makePlayerParameter("players"));
    clear.mParameters.push_back(makeEnumParameter("clear", "CameraControlSchemeClear", {"clear"}));
    return {set, clear};
}

bool ControlSchemeCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    const bool setting = arguments.size() == 3 && arguments[1] == "set";
    const bool clearing = arguments.size() == 2 && arguments[1] == "clear";
    const std::vector<std::string> &names = schemeNames();
    const auto name = setting ? std::find(names.begin(), names.end(), arguments[2]) : names.end();
    if (!clearing && name == names.end()) {
        sendUsageError(sender);
        return false;
    }

    const std::vector<ServerPlayer *> targets = mHandler.resolveTargets(sender, arguments[0]);
    if (targets.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    std::vector<ServerPlayer *> changed;
    std::vector<ServerPlayer *> refused;
    for (ServerPlayer *target: targets) {
        const bool done = clearing ? target->resetControlScheme()
                                   : target->chooseControlScheme((ControlScheme) (name - names.begin()));
        (done ? changed : refused).push_back(target);
    }
    if (!changed.empty())
        sender.sendTranslation("commands.controlscheme.success", {joinPlayerNames(changed)});
    if (!refused.empty())
        sender.sendTranslation("commands.controlscheme.failed", {joinPlayerNames(refused)});
    return !changed.empty();
}
