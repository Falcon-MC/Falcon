#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Protocol/Types/AdventureSettingData.h"

// one operator per line: the last recorded name, a tab, the verified xuid, an optional tab and the
// rank (any, gamedirectors, admin, host, owner); a line without a rank means gamedirectors
class OpList {
public:
    explicit OpList(const std::string &path);

    // by the verified account only: anyone can take a name
    bool isOp(const std::string &xuid) const;

    // the rank of the recorded account, Any when the account is not an operator
    CommandPermission getLevel(const std::string &xuid) const;

    // an online player resolves through its xuid; a player without one (offline mode) through
    // its name, the only identity the server has for it
    CommandPermission getLevel(const std::string &name, const std::string &xuid) const;
    bool isOp(const std::string &name, const std::string &xuid) const;

    std::vector<std::string> getNames() const;

    // an explicit grant goes to whoever holds the name now: the account on record is replaced
    void addOp(const std::string &name, const std::string &xuid = std::string(),
               CommandPermission level = CommandPermission::GameDirectors);

    void removeOp(const std::string &name, const std::string &xuid = {});

    void reload();

private:
    void _save() const;

    struct Entry {
        std::string mXuid;
        CommandPermission mLevel = CommandPermission::GameDirectors;
    };

    std::string mPath;
    std::unordered_map<std::string, Entry> mEntries;
};

// the file spelling of a rank; std::nullopt when the name is not one of any/gamedirectors/admin/host/owner
std::optional<std::string> opLevelName(CommandPermission level);

// the rank behind its file spelling; std::nullopt for an unknown name or internal
std::optional<CommandPermission> opLevelFromName(const std::string &name);
