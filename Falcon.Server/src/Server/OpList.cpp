#include "Server/OpList.h"

#include "Core/Text/StringUtil.h"

#include <algorithm>
#include <fstream>

std::optional<CommandPermission> opLevelFromName(const std::string &name) {
    if (name == "any")
        return CommandPermission::Any;
    if (name == "gamedirectors")
        return CommandPermission::GameDirectors;
    if (name == "admin")
        return CommandPermission::Admin;
    if (name == "host")
        return CommandPermission::Host;
    if (name == "owner")
        return CommandPermission::Owner;
    return std::nullopt;
}

std::optional<std::string> opLevelName(CommandPermission level) {
    switch (level) {
        case CommandPermission::Any:
            return "any";
        case CommandPermission::GameDirectors:
            return "gamedirectors";
        case CommandPermission::Admin:
            return "admin";
        case CommandPermission::Host:
            return "host";
        case CommandPermission::Owner:
            return "owner";
        default:
            return std::nullopt;
    }
}

OpList::OpList(const std::string &path) : mPath(path) {
    reload();
}

void OpList::reload() {
    mEntries.clear();

    std::ifstream file(mPath);
    if (!file.is_open())
        return;

    std::string line;
    while (std::getline(file, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        if (line.empty())
            continue;

        const size_t separator = line.find('\t');
        const std::string name = StringUtil::toLowerCase(line.substr(0, separator));
        if (name.empty())
            continue;

        Entry entry;
        if (separator != std::string::npos) {
            const size_t levelStart = line.find('\t', separator + 1);
            entry.mXuid = levelStart == std::string::npos
                                 ? line.substr(separator + 1)
                                 : line.substr(separator + 1, levelStart - separator - 1);
            if (levelStart != std::string::npos) {
                const CommandPermission parsed = opLevelFromName(StringUtil::toLowerCase(
                        line.substr(levelStart + 1))).value_or(CommandPermission::GameDirectors);
                entry.mLevel = parsed;
            }
        }
        mEntries[name] = entry;
    }
}

CommandPermission OpList::getLevel(const std::string &xuid) const {
    if (xuid.empty())
        return CommandPermission::Any;

    const auto found = std::find_if(mEntries.begin(), mEntries.end(),
                                    [&xuid](const auto &entry) { return entry.second.mXuid == xuid; });
    return found == mEntries.end() ? CommandPermission::Any : found->second.mLevel;
}

bool OpList::isOp(const std::string &xuid) const {
    return getLevel(xuid) != CommandPermission::Any;
}

CommandPermission OpList::getNameLevel(const std::string &name) const {
    const auto found = mEntries.find(StringUtil::toLowerCase(name));
    return found == mEntries.end() || !found->second.mXuid.empty() ? CommandPermission::Any : found->second.mLevel;
}

void OpList::bindXuid(const std::string &name, const std::string &xuid) {
    if (xuid.empty())
        return;

    const std::string lowered = StringUtil::toLowerCase(name);
    const auto found = mEntries.find(lowered);
    if (found != mEntries.end() && found->second.mXuid.empty())
        _record(lowered, {xuid, found->second.mLevel});
}

std::vector<std::string> OpList::getNames() const {
    std::vector<std::string> names;
    names.reserve(mEntries.size());

    for (const auto &entry: mEntries)
        names.push_back(entry.first);

    return names;
}

void OpList::addOp(const std::string &name, const std::string &xuid, CommandPermission level) {
    const std::string lowered = StringUtil::toLowerCase(name);
    const auto found = mEntries.find(lowered);
    if (found != mEntries.end()) {
        const Entry &known = found->second;
        if ((known.mXuid == xuid && known.mLevel == level) || (xuid.empty() && !known.mXuid.empty()))
            return;
    }

    _record(lowered, {xuid, level});
}

void OpList::removeOp(const std::string &name) {
    if (mEntries.erase(StringUtil::toLowerCase(name)) != 0)
        _save();
}

void OpList::removeOp(const std::string &name, const std::string &xuid) {
    const std::string lowered = StringUtil::toLowerCase(name);
    if (std::erase_if(mEntries, [&](const auto &entry) {
            return entry.second.mXuid.empty() ? entry.first == lowered : entry.second.mXuid == xuid;
        }) != 0)
        _save();
}

void OpList::_record(const std::string &name, const Entry &entry) {
    // a renamed account keeps one line, or its old rank could win over the new one
    if (!entry.mXuid.empty())
        std::erase_if(mEntries, [&](const auto &other) { return other.second.mXuid == entry.mXuid; });

    mEntries[name] = entry;
    _save();
}

void OpList::_save() const {
    std::ofstream file(mPath, std::ios::trunc);
    if (!file.is_open())
        return;

    for (const auto &entry: mEntries) {
        file << entry.first;
        const std::optional<std::string> level = opLevelName(entry.second.mLevel);
        // gamedirectors is the file default: keep the historical two-column lines when it holds
        const bool ranked = level && entry.second.mLevel != CommandPermission::GameDirectors;
        // the rank is the third column: the xuid keeps its own, even empty
        if (ranked || !entry.second.mXuid.empty())
            file << '\t' << entry.second.mXuid;
        if (ranked)
            file << '\t' << *level;
        file << "\n";
    }
}
