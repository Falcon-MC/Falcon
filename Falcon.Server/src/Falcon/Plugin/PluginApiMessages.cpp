#include "Falcon/Plugin/PluginApiHelpers.h"
#include "Falcon/Plugin/PluginServerApi.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Commands/CommandLists.h"
#include "Server/Commands/CommandOrigin.h"
#include "Server/Localization.h"
#include "Server/MessageChannels.h"
#include "Server/Translatable.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace PluginApiHelpers;

namespace {
    constexpr uint32_t MAX_PARTS = 256;
    constexpr int MAX_DEPTH = 8;
    constexpr int32_t UNSENT = -1;

    // the part at next and its parameters, next left after them; false when the list does not hold them all
    bool readPart(const FalconMessagePart *parts, uint32_t count, uint32_t &next, int depth, TranslatableParam &out) {
        if (next >= count || depth > MAX_DEPTH)
            return false;

        const FalconMessagePart &part = parts[next++];
        if (part.text == nullptr || part.kind > FALCON_MESSAGE_PART_CLIENT_KEY)
            return false;
        if (part.kind == FALCON_MESSAGE_PART_TEXT) {
            out = Translatable::raw(part.text);
            return part.parameterCount == 0;
        }

        // a wrong number ends at the first part missing, before it allocates anything
        std::vector<TranslatableParam> parameters;
        for (uint32_t index = 0; index < part.parameterCount; ++index) {
            TranslatableParam parameter;
            if (!readPart(parts, count, next, depth + 1, parameter))
                return false;
            parameters.push_back(std::move(parameter));
        }
        out = Translatable::nested(part.kind == FALCON_MESSAGE_PART_CLIENT_KEY
                                           ? Translatable::vanilla(part.text, std::move(parameters))
                                           : Translatable::server(part.text, std::move(parameters)));
        return true;
    }

    std::optional<Translatable> readMessage(const FalconMessagePart *parts, uint32_t count) {
        if (parts == nullptr || count == 0 || count > MAX_PARTS)
            return std::nullopt;

        TranslatableParam message;
        uint32_t next = 0;
        if (!readPart(parts, count, next, 0, message) || next != count || message.mNested == nullptr)
            return std::nullopt;
        return *message.mNested;
    }

    MessageChannels &channels() {
        return owner().getChannels();
    }

    int registerTranslations(FalconPlugin *source, const char *locale, const char *content) {
        if (locale == nullptr || *locale == '\0' || content == nullptr)
            return 0;
        Localization &localization = Localization::getInstance();
        uint32_t &texts = plugin(source)->mTranslationSource;
        if (texts == 0)
            texts = localization.openSource();
        localization.registerSource(texts, locale, content);
        // command descriptions may be keys of these texts
        owner().getCommandLists().refresh();
        return 1;
    }

    const char *translate(const char *locale, const FalconMessagePart *parts, uint32_t count) {
        const std::optional<Translatable> message = readMessage(parts, count);
        if (locale == nullptr || !message.has_value())
            return nullptr;
        const Localization &localization = Localization::getInstance();
        return hold(localization.resolveTranslatable(*message, localization.resolveLocale(locale)));
    }

    int playerSendTranslated(FalconPlayer *target, const FalconMessagePart *parts, uint32_t count) {
        const std::optional<Translatable> message = readMessage(parts, count);
        if (!message.has_value())
            return 0;
        player(target)->sendTranslatable(*message);
        return 1;
    }

    int senderSendTranslated(FalconCommandSender *source, const FalconMessagePart *parts, uint32_t count) {
        const std::optional<Translatable> message = readMessage(parts, count);
        if (!message.has_value())
            return 0;
        sender(source)->sendTranslatable(*message);
        return 1;
    }

    int broadcastTranslated(const FalconMessagePart *parts, uint32_t count) {
        const std::optional<Translatable> message = readMessage(parts, count);
        if (!message.has_value())
            return 0;
        owner().broadcastTranslated(*message);
        return 1;
    }

    int registerChannel(FalconPlugin *source, const char *name, const char *permission, const char *prefix) {
        if (name == nullptr)
            return 0;
        return channels().add(name, permission == nullptr ? "" : permission, prefix == nullptr ? "" : prefix,
                              plugin(source))
                       ? 1
                       : 0;
    }

    int unregisterChannel(FalconPlugin *source, const char *name) {
        return name != nullptr && channels().remove(name, plugin(source)) ? 1 : 0;
    }

    uint32_t channelCount() {
        return (uint32_t) channels().names().size();
    }

    const char *channelName(uint32_t index) {
        const std::vector<std::string> names = channels().names();
        return index < names.size() ? hold(names[index]) : nullptr;
    }

    int channelAddPlayer(const char *channel, FalconPlayer *target) {
        return channel != nullptr && channels().addPlayer(channel, *player(target)) ? 1 : 0;
    }

    int channelRemovePlayer(const char *channel, FalconPlayer *target) {
        return channel != nullptr && channels().removePlayer(channel, *player(target)) ? 1 : 0;
    }

    int channelHasPlayer(const char *channel, FalconPlayer *target) {
        return channel != nullptr && channels().reaches(channel, *player(target)) ? 1 : 0;
    }

    int32_t reached(std::optional<size_t> players) {
        return players.has_value() ? (int32_t) *players : UNSENT;
    }

    int32_t channelSendMessage(const char *channel, const char *message) {
        if (channel == nullptr || message == nullptr)
            return UNSENT;
        return reached(channels().send(channel, std::string(message)));
    }

    int32_t channelSendTranslated(const char *channel, const FalconMessagePart *parts, uint32_t count) {
        const std::optional<Translatable> message = readMessage(parts, count);
        if (channel == nullptr || !message.has_value())
            return UNSENT;
        return reached(channels().send(channel, *message));
    }

    int playerSetChatChannel(FalconPlayer *target, const char *channel) {
        return channels().setChat(*player(target), channel == nullptr ? "" : channel) ? 1 : 0;
    }

    const char *playerChatChannel(FalconPlayer *target) {
        std::string channel = channels().chatOf(*player(target));
        return channel.empty() ? nullptr : hold(std::move(channel));
    }

    const char *eventChatChannel(FalconEvent *target) {
        const std::string &channel = event(target)->mChatChannel;
        return channel.empty() ? nullptr : hold(channel);
    }
}

void PluginServerApi::fillMessages(FalconServerApi &api) {
    api.registerTranslations = FALCON_API_GUARD(registerTranslations);
    api.translate = FALCON_API_GUARD(translate);
    api.playerSendTranslated = FALCON_API_GUARD(playerSendTranslated);
    api.senderSendTranslated = FALCON_API_GUARD(senderSendTranslated);
    api.broadcastTranslated = FALCON_API_GUARD(broadcastTranslated);
    api.registerChannel = FALCON_API_GUARD(registerChannel);
    api.unregisterChannel = FALCON_API_GUARD(unregisterChannel);
    api.channelCount = FALCON_API_GUARD(channelCount);
    api.channelName = FALCON_API_GUARD(channelName);
    api.channelAddPlayer = FALCON_API_GUARD(channelAddPlayer);
    api.channelRemovePlayer = FALCON_API_GUARD(channelRemovePlayer);
    api.channelHasPlayer = FALCON_API_GUARD(channelHasPlayer);
    api.channelSendMessage = FALCON_API_GUARD_OR(channelSendMessage, UNSENT);
    api.channelSendTranslated = FALCON_API_GUARD_OR(channelSendTranslated, UNSENT);
    api.playerSetChatChannel = FALCON_API_GUARD(playerSetChatChannel);
    api.playerChatChannel = FALCON_API_GUARD(playerChatChannel);
    api.eventChatChannel = FALCON_API_GUARD(eventChatChannel);
}
