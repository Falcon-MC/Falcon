#include "Server/Commands/TellCommand.h"

#include "Core/Event/EventBus.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/Handler/ChatHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/MuteList.h"

TellCommand::TellCommand(ServerNetworkHandler &handler)
        : Command("tell", "commands.tell.description", "/tell <target> <message>", {"msg", "w"}), mHandler(handler) {}

CommandPermission TellCommand::getRequiredPermission() const {
    return CommandPermission::Any;
}

std::vector<CommandOverloadData> TellCommand::getOverloads() const {
    CommandParamData messageParameter;
    messageParameter.mName = "message";
    messageParameter.mHasType = true;
    messageParameter.mType = CommandParamType::Message;

    CommandOverloadData overload;
    overload.mParameters.push_back(makePlayerParameter("target"));
    overload.mParameters.push_back(messageParameter);

    return {overload};
}

bool TellCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    if (arguments.size() < 2) {
        sendUsageError(sender);
        return false;
    }

    std::string message = joinArguments(arguments, 1);
    if (message.empty()) {
        sendUsageError(sender);
        return false;
    }

    std::vector<ServerPlayer *> targets = mHandler.resolveTargets(sender, arguments[0]);
    if (targets.empty()) {
        sender.sendTranslation("commands.generic.noTargetMatch", {});
        return false;
    }

    if (!sender.acceptsMessage(message) || !ChatHandler::canSend(mHandler, sender))
        return false;

    MuteList &mutes = mHandler.getMuteList();
    const auto filterRecipients = [&] {
        std::erase_if(targets, [&](const ServerPlayer *target) { return mutes.find(*target) != nullptr; });
        return !targets.empty();
    };
    if (!filterRecipients()) {
        sender.sendTranslation("commands.generic.canceled", {});
        return false;
    }

    ServerPlayer *self = sender.asPlayer();
    const std::string senderName = sender.getSenderName();

    // a player's message goes through the chat event with its targets, and stops if cancelled
    if (self && mHandler.getEventBus().before().mChatSend.hasSubscribers()) {
        PlayerChatBeforeEvent before(*self, message);
        before.mTargets = &targets;
        mHandler.getEventBus().before().mChatSend.emit(before);
        // a chat listener can mute a participant before the whisper is delivered
        if (before.isCancelled() || !filterRecipients()) {
            sender.sendTranslation("commands.generic.canceled", {});
            return false;
        }
        if (!ChatHandler::canSend(mHandler, sender))
            return false;
    }

    const bool translate = ChatHandler::canTranslate(senderName, message);
    bool delivered = false;
    for (ServerPlayer *target: targets) {
        if (self != nullptr && target == self) {
            sender.sendTranslation("commands.message.sameTarget", {});
            continue;
        }

        if (translate)
            target->sendTranslation("commands.message.display.incoming", {senderName, message});
        else
            target->sendMessage(target->localize("commands.message.display.incoming", {senderName, message}));
        if (ChatHandler::canTranslate(target->getName(), message))
            sender.sendTranslation("commands.message.display.outgoing", {target->getName(), message});
        else
            sender.sendLocalized("commands.message.display.outgoing", {target->getName(), message});
        delivered = true;
    }

    if (self != nullptr) {
        PlayerChatAfterEvent after(*self, message);
        after.mTargets = &targets;
        mHandler.getEventBus().after().mChatSend.emit(after);
    }
    return delivered;
}
