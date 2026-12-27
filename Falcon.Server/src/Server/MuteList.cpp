#include "Server/MuteList.h"

#include "Core/Debug/BedrockLog.h"
#include "Core/Json/Json.h"
#include "Core/Text/StringUtil.h"
#include "Network/ServerNetworkHandler.h"
#include "Server/Localization.h"
#include "World/Actor/Player/ServerPlayer.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace {
    int64_t nowSeconds() {
        using namespace std::chrono;
        return duration_cast<seconds>(system_clock::now().time_since_epoch()).count();
    }

    bool matches(const MuteEntry &entry, const std::string &lower, const std::string &xuid) {
        if (!xuid.empty() && !entry.mXuid.empty())
            return xuid == entry.mXuid;
        return StringUtil::toLowerCase(entry.mName) == lower;
    }
}

std::string MuteEntry::remaining(const std::string &locale) const {
    if (mExpiresAt == 0)
        return Localization::getInstance().translate(locale, "falcon.mute.permanent", {});
    int64_t seconds = std::max<int64_t>(1, mExpiresAt - nowSeconds());
    std::string result;
    for (const auto &[unit, suffix]: {std::pair{86400, 'd'}, {3600, 'h'}, {60, 'm'}, {1, 's'}}) {
        if (seconds < unit)
            continue;
        if (!result.empty())
            result += " ";
        result += std::to_string(seconds / unit) + suffix;
        seconds %= unit;
    }
    return result;
}

std::string MuteEntry::notice(const ServerPlayer &player) const {
    std::string message = player.localize("falcon.mute.notice", {remaining(player.getLocale())});
    if (!mReason.empty())
        message += " " + mReason;
    return message;
}

MuteList::MuteList(ServerNetworkHandler &owner, const std::string &path) : mOwner(owner), mPath(path) {
    mLoaded = _load();
    if (!mLoaded)
        LOG_WARN(LogAreaID::Server, "Could not read %s, refusing to overwrite it", mPath.c_str());
}

bool MuteList::_load() {
    std::ifstream file(mPath);
    if (!file) {
        std::error_code error;
        return !std::filesystem::exists(mPath, error) && !error;
    }
    std::ostringstream text;
    text << file.rdbuf();
    const auto root = json::parse(text.str());
    if (!root || !root->isArray())
        return false;

    const int64_t now = nowSeconds();
    for (const auto &row: root->mArray) {
        const auto *name = row->get("name");
        const auto *expires = row->get("expiresAt");
        if (!name || name->string().empty() || !expires || !expires->mInteger || expires->mNumber < 0
            || expires->mNumber > 253402300799.0)
            return false;
        MuteEntry entry;
        entry.mName = name->string();
        entry.mExpiresAt = (int64_t) expires->mNumber;
        if (entry.mExpiresAt != 0 && entry.mExpiresAt <= now)
            continue;
        if (const auto *xuid = row->get("xuid"))
            entry.mXuid = xuid->string();
        if (const auto *reason = row->get("reason"))
            entry.mReason = reason->string();
        if (const auto *source = row->get("source"))
            entry.mSource = source->string();
        mEntries.push_back(std::move(entry));
    }
    mNextExpiry = now;
    return true;
}

bool MuteList::_save(std::vector<MuteEntry> entries) {
    if (!mLoaded)
        return false;
    const std::string pending = mPath + ".tmp";
    std::ofstream out(pending, std::ios::trunc);
    out << "[\n";
    const char *separator = "";
    for (const auto &entry: entries) {
        out << separator << "  {\"name\":" << json::quote(entry.mName) << ",\"xuid\":" << json::quote(entry.mXuid)
            << ",\"reason\":" << json::quote(entry.mReason) << ",\"source\":" << json::quote(entry.mSource)
            << ",\"expiresAt\":" << entry.mExpiresAt << "}";
        separator = ",\n";
    }
    out << "\n]\n";
    out.close();
    if (!out)
        return false;
    std::error_code error;
    std::filesystem::rename(pending, mPath, error);
    if (error)
        return false;
    mEntries = std::move(entries);
    mNextExpiry = nowSeconds();
    return true;
}

const std::vector<MuteEntry> &MuteList::active() {
    if (mNextExpiry == 0)
        return mEntries;
    const int64_t now = nowSeconds();
    if (now < mNextExpiry)
        return mEntries;

    mNextExpiry = 0;
    std::erase_if(mEntries, [&](const MuteEntry &entry) {
        if (entry.mExpiresAt == 0)
            return false;
        if (entry.mExpiresAt <= now)
            return true;
        if (mNextExpiry == 0 || entry.mExpiresAt < mNextExpiry)
            mNextExpiry = entry.mExpiresAt;
        return false;
    });
    return mEntries;
}

const MuteEntry *MuteList::_find(const std::string &name, const std::string &xuid) {
    if (active().empty())
        return nullptr;
    const std::string lower = StringUtil::toLowerCase(name);
    for (const auto &entry: mEntries) {
        if (matches(entry, lower, xuid))
            return &entry;
    }
    return nullptr;
}

const MuteEntry *MuteList::find(const ServerPlayer &player) {
    return _find(player.getName(), player.getXuid());
}

const MuteEntry *MuteList::find(const std::string &name) {
    const ServerPlayer *player = mOwner.getPlayerByExactName(name);
    return player ? find(*player) : _find(name, "");
}

void MuteList::bindAccount(const ServerPlayer &player) {
    if (player.getXuid().empty())
        return;
    const auto *entry = find(player);
    if (!entry || (entry->mXuid == player.getXuid() && entry->mName == player.getName()))
        return;
    auto entries = mEntries;
    auto &bound = entries[entry - mEntries.data()];
    bound.mName = player.getName();
    bound.mXuid = player.getXuid();
    if (!_save(std::move(entries)))
        LOG_WARN(LogAreaID::Server, "Could not update %s", mPath.c_str());
}

bool MuteList::mute(const std::string &name, uint32_t seconds, const std::string &reason, const std::string &source) {
    if (name.empty())
        return false;
    ServerPlayer *player = mOwner.getPlayerByExactName(name);
    const MuteEntry *previous = player ? find(*player) : _find(name, "");
    MuteEntry entry;
    entry.mName = player ? player->getName() : name;
    if (player && !player->getXuid().empty())
        entry.mXuid = player->getXuid();
    else if (previous)
        entry.mXuid = previous->mXuid;
    entry.mReason = reason;
    entry.mSource = source;
    entry.mExpiresAt = seconds == 0 ? 0 : nowSeconds() + seconds;
    auto entries = mEntries;
    if (previous)
        entries[previous - mEntries.data()] = entry;
    else
        entries.push_back(entry);
    if (!_save(std::move(entries)))
        return false;
    if (player)
        player->sendMessage(entry.notice(*player));
    return true;
}

bool MuteList::unmute(const std::string &name) {
    const auto *entry = find(name);
    if (!entry)
        return false;
    auto entries = mEntries;
    entries.erase(entries.begin() + (entry - mEntries.data()));
    if (!_save(std::move(entries)))
        return false;
    if (ServerPlayer *player = mOwner.getPlayerByExactName(name))
        player->sendMessage(player->localize("falcon.mute.restored"));
    return true;
}
