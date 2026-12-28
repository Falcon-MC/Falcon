#include "Network/Handler/ChatHandler.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Text/StringUtil.h"
#include "Core/Event/EventBus.h"
#include "World/Actor/Player/ServerPlayer.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/Localization.h"
#include "Server/MessageChannels.h"
#include "Server/MuteList.h"

bool ChatHandler::canSend(ServerNetworkHandler &owner, CommandOrigin &sender) {
    ServerPlayer *author = sender.permissionPlayer();
    ServerPlayer *speaker = sender.asPlayer();
    MuteList &list = owner.getMuteList();
    if (author) {
        if (const auto *mute = list.find(*author)) {
            sender.sendMessage(mute->notice(*author));
            return false;
        }
    }
    // /execute as can give the command a different speaker
    if (speaker && speaker != author && list.find(*speaker)) {
        sender.sendTranslation("commands.generic.canceled", {});
        return false;
    }
    return true;
}

bool ChatHandler::canTranslate(const std::string &name, const std::string &message) {
    // the client expands %keys inside translation parameters, even when a player typed them
    return name.find('%') == std::string::npos && message.find('%') == std::string::npos;
}

bool ChatHandler::broadcastChat(ServerNetworkHandler &owner, ServerPlayer &player, const std::string &message) {
    if (const auto *mute = owner.getMuteList().find(player)) {
        player.sendMessage(mute->notice(player));
        return false;
    }
    MessageChannels &channels = owner.getChannels();
    const std::string channel = channels.chatOf(player);
    std::vector<ServerPlayer *> audience;
    if (!channel.empty()) {
        if (!channels.reaches(channel, player)) {
            channels.setChat(player, "");
            player.sendMessage(Localization::getInstance().translate(player.getLocale(), "falcon.chat.channelClosed",
                                                                     {channel}));
            return false;
        }
        audience = channels.audience(channel);
    }

    PlayerChatBeforeEvent before(player, message);
    before.mTargets = channel.empty() ? nullptr : &audience;
    before.mChannel = channel;
    owner.getEventBus().before().mChatSend.emit(before);
    if (before.isCancelled())
        return true;

    const std::string &finalMessage = before.mMessage;

    const std::string place = channel.empty() ? std::string() : "[" + channel + "] ";
    LOG_INFO(LogAreaID::Server, "%s<%s> %s", place.c_str(), player.getName().c_str(),
             StringUtil::printable(finalMessage, 512).c_str());

    const ServerPlayer::ChatStyle &style = player.getChatStyle();
    TextPacket chat;
    chat.mType = TextPacket::Type::Chat;
    // Use the same account identity as the player list, independently of display-name formatting.
    chat.mXuid = player.getXuid();
    chat.mSourceName = channels.prefixOf(channel) + style.mNamePrefix + player.getName() + style.mNameSuffix;
    chat.mMessage = style.mMessagePrefix + finalMessage;

    if (channel.empty()) {
        for (auto &entry: owner.getPlayers()) {
            if (entry.second.isSpawned())
                audience.push_back(&entry.second);
        }
    }

    const bool individualHooks = owner.getNetworkHandler().hasSendHook();
    std::vector<NetworkIdentifier> recipients;
    if (!individualHooks)
        recipients.reserve(audience.size());
    for (const ServerPlayer *recipient: audience) {
        if (recipient == &player) {
            // Echo only to the author, after channel membership and cancellation checks.
            // Other clients still need the authenticated sender for player chat.
            TextPacket echo;
            if (canTranslate(chat.mSourceName, chat.mMessage)) {
                echo.mType = TextPacket::Type::Translation;
                echo.mNeedsTranslation = true;
                echo.mMessage = "chat.type.text";
                echo.mParameters = {chat.mSourceName, chat.mMessage};
            } else {
                echo.mType = TextPacket::Type::Raw;
                echo.mMessage = "<" + chat.mSourceName + "> " + chat.mMessage;
            }
            owner.getNetworkHandler().send(recipient->getNetworkIdentifier(), echo, owner.getCodecContext());
        } else if (individualHooks)
            owner.getNetworkHandler().send(recipient->getNetworkIdentifier(), chat, owner.getCodecContext());
        else
            recipients.push_back(recipient->getNetworkIdentifier());
    }
    if (!individualHooks && !recipients.empty())
        owner.getNetworkHandler().sendToMany(recipients, chat, owner.getCodecContext());

    PlayerChatAfterEvent after(player, finalMessage);
    after.mTargets = channel.empty() ? nullptr : &audience;
    after.mChannel = channel;
    owner.getEventBus().after().mChatSend.emit(after);
    return true;
}
