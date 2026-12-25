#include "Server/MessageChannels.h"

#include "Falcon/Plugin/PluginManager.h"
#include "Falcon/Plugin/PluginPermissions.h"
#include "Network/Handler/NetworkHandler.h"
#include "Network/ServerNetworkHandler.h"
#include "Protocol/Packets/TextPacket.h"
#include "Server/Translatable.h"
#include "World/Actor/Player/ServerPlayer.h"

MessageChannels::MessageChannels(ServerNetworkHandler &owner) : mOwner(owner) {}

bool MessageChannels::add(const std::string &name, const std::string &permission, const std::string &prefix,
                          const LoadedPlugin *plugin) {
    if (name.empty())
        return false;

    const auto [entry, added] = mChannels.try_emplace(name);
    if (!added)
        return false;
    entry->second.mPermission = permission;
    entry->second.mPrefix = prefix;
    entry->second.mPlugin = plugin;
    return true;
}

bool MessageChannels::remove(const std::string &name, const LoadedPlugin *plugin) {
    const auto found = mChannels.find(name);
    if (found == mChannels.end() || found->second.mPlugin != plugin)
        return false;
    mChannels.erase(found);
    return true;
}

void MessageChannels::clearPlugin(const LoadedPlugin &plugin) {
    std::erase_if(mChannels, [&plugin](const auto &entry) { return entry.second.mPlugin == &plugin; });
}

void MessageChannels::forgetPlayer(const ServerPlayer &player) {
    for (auto &[name, channel]: mChannels)
        channel.mAdded.erase(player.getUniqueId());
    mChats.erase(player.getUniqueId());
    refresh();
}

void MessageChannels::refresh() {
    ++mPlayerRevision;
}

std::vector<std::string> MessageChannels::names() const {
    std::vector<std::string> names;
    names.reserve(mChannels.size());
    for (const auto &[name, channel]: mChannels)
        names.push_back(name);
    return names;
}

bool MessageChannels::addPlayer(const std::string &name, const ServerPlayer &player) {
    const auto found = mChannels.find(name);
    if (found == mChannels.end())
        return false;
    if (found->second.mAdded.insert(player.getUniqueId()).second)
        found->second.mPlayerRevision = 0;
    return true;
}

bool MessageChannels::removePlayer(const std::string &name, const ServerPlayer &player) {
    const auto found = mChannels.find(name);
    if (found == mChannels.end() || found->second.mAdded.erase(player.getUniqueId()) == 0)
        return false;
    found->second.mPlayerRevision = 0;
    return true;
}

bool MessageChannels::reaches(const std::string &name, const ServerPlayer &player) const {
    const auto found = mChannels.find(name);
    return found != mChannels.end() && _reaches(found->second, player);
}

bool MessageChannels::_reaches(const Channel &channel, const ServerPlayer &player) const {
    return channel.mAdded.contains(player.getUniqueId())
           || (!channel.mPermission.empty()
               && mOwner.getPluginManager().getPermissions().hasPermission(player, channel.mPermission));
}

const std::vector<ServerPlayer *> &MessageChannels::audience(const std::string &name) {
    static const std::vector<ServerPlayer *> nobody;
    const auto found = mChannels.find(name);
    if (found == mChannels.end())
        return nobody;

    Channel &channel = found->second;
    const uint64_t permissions = mOwner.getPluginManager().getPermissions().getRevision();
    if (channel.mPermissionRevision == permissions && channel.mPlayerRevision == mPlayerRevision)
        return channel.mAudience;

    channel.mPermissionRevision = permissions;
    channel.mPlayerRevision = mPlayerRevision;
    channel.mAudience.clear();
    for (auto &entry: mOwner.getPlayers()) {
        if (entry.second.isSpawned() && _reaches(channel, entry.second))
            channel.mAudience.push_back(&entry.second);
    }
    return channel.mAudience;
}

std::optional<size_t> MessageChannels::send(const std::string &name, const std::string &message) {
    if (!mChannels.contains(name))
        return std::nullopt;

    std::vector<NetworkIdentifier> recipients;
    for (const ServerPlayer *player: audience(name))
        recipients.push_back(player->getNetworkIdentifier());

    TextPacket text;
    text.mType = TextPacket::Type::Raw;
    text.mMessage = message;
    mOwner.getNetworkHandler().sendToMany(recipients, text, mOwner.getCodecContext());
    return recipients.size();
}

std::optional<size_t> MessageChannels::send(const std::string &name, const Translatable &message) {
    if (!mChannels.contains(name))
        return std::nullopt;

    const std::vector<ServerPlayer *> &players = audience(name);
    const size_t reached = players.size();
    mOwner.sendTranslated(players, message);
    return reached;
}

bool MessageChannels::setChat(const ServerPlayer &player, const std::string &name) {
    if (name.empty()) {
        mChats.erase(player.getUniqueId());
        return true;
    }
    if (!reaches(name, player))
        return false;
    mChats[player.getUniqueId()] = name;
    return true;
}

std::string MessageChannels::chatOf(const ServerPlayer &player) const {
    const auto found = mChats.find(player.getUniqueId());
    return found == mChats.end() ? std::string() : found->second;
}

std::string MessageChannels::prefixOf(const std::string &name) const {
    const auto found = mChannels.find(name);
    return found == mChannels.end() ? std::string() : found->second.mPrefix;
}
