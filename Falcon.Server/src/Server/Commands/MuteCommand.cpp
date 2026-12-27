#include "Server/Commands/MuteCommand.h"

#include "Core/Text/StringUtil.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/MuteList.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <charconv>
#include <limits>

namespace {
    bool duration(const std::string &text, uint32_t &seconds) {
        uint32_t multiplier;
        switch (text.back()) {
            case 's': multiplier = 1; break;
            case 'm': multiplier = 60; break;
            case 'h': multiplier = 3600; break;
            case 'd': multiplier = 86400; break;
            default: return false;
        }
        const char *end = text.data() + text.size() - 1;
        uint32_t count;
        const auto result = std::from_chars(text.data(), end, count);
        if (result.ec != std::errc() || result.ptr != end || count == 0
            || count > std::numeric_limits<uint32_t>::max() / multiplier)
            return false;
        seconds = count * multiplier;
        return true;
    }
}

MuteCommand::MuteCommand(ServerNetworkHandler &handler, bool unmute)
        : Command(unmute ? "unmute" : "mute", unmute ? "Restores a player's chat" : "Mutes a player's chat",
                  unmute ? "/unmute <player>" : "/mute <player> [duration] [reason]"),
          mHandler(handler), mUnmute(unmute) {}

std::vector<CommandOverloadData> MuteCommand::getOverloads() const {
    CommandOverloadData overload;
    overload.mParameters.push_back(makePlayerParameter("player"));
    if (!mUnmute) {
        overload.mParameters.push_back(makeTypedParameter("duration", CommandParamType::String, true));
        overload.mParameters.push_back(makeTypedParameter("reason", CommandParamType::Message, true));
    }
    return {overload};
}

bool MuteCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.empty() || arguments[0].empty() || (mUnmute && arguments.size() != 1)) {
        sendUsageError(sender);
        return false;
    }

    uint32_t seconds = 0;
    size_t reasonStart = 1;
    if (arguments.size() > 1 && !arguments[1].empty()) {
        const std::string token = StringUtil::toLowerCase(arguments[1]);
        if (token == "permanent") {
            reasonStart = 2;
        } else if (token.find_first_of("0123456789+-") == 0) {
            // a mistyped duration must never turn a temporary mute into a permanent one
            if (!duration(token, seconds)) {
                sender.sendLocalized("falcon.mute.duration");
                return false;
            }
            reasonStart = 2;
        }
    }

    std::vector<std::string> names;
    if (arguments[0].starts_with('@')) {
        for (const ServerPlayer *target: mHandler.resolveTargets(sender, arguments[0]))
            names.push_back(target->getName());
        if (names.empty()) {
            sender.sendTranslation("commands.generic.noTargetMatch", {});
            return false;
        }
    } else {
        names.push_back(arguments[0]);
    }

    MuteList &list = mHandler.getMuteList();
    const std::string reason = joinArguments(arguments, reasonStart);
    bool changed = false;
    for (const std::string &name: names) {
        if (mUnmute && !list.find(name)) {
            sender.sendLocalized("falcon.mute.inactive", {name});
            continue;
        }
        if (mUnmute ? !list.unmute(name) : !list.mute(name, seconds, reason, sender.getSenderName())) {
            sender.sendLocalized("falcon.mute.failed", {name});
            continue;
        }
        changed = true;
        if (mUnmute)
            sender.sendLocalized("falcon.mute.removed", {name});
        else if (const auto *entry = list.find(name))
            sender.sendLocalized("falcon.mute.added", {name, entry->remaining(sender.getLocale())});
    }
    return changed;
}

MuteListCommand::MuteListCommand(ServerNetworkHandler &handler)
        : Command("mutelist", "Lists active mutes", "/mutelist"), mHandler(handler) {}

bool MuteListCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (!arguments.empty()) {
        sendUsageError(sender);
        return false;
    }
    const auto entries = mHandler.getMuteList().active();
    sender.sendLocalized("falcon.mute.list", {std::to_string(entries.size())});
    for (const auto &entry: entries) {
        std::string line = entry.mName + " (" + entry.remaining(sender.getLocale()) + ")";
        if (!entry.mReason.empty())
            line += " " + entry.mReason;
        sender.sendMessage(line);
    }
    return true;
}
