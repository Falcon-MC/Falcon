#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "Protocol/Types/AdventureSettingData.h"

// one operator per line: the last recorded name, a tab, the verified xuid, an optional tab and the
// rank (any, gamedirectors, admin, host, owner); a line without a rank means gamedirectors.
// a name alone, typed by hand or in the setup wizard, waits for the account that comes with it
class OpList {
public:
    explicit OpList(const std::string &path);

    // by the verified account only: anyone can take a name
    bool isOp(const std::string &xuid) const;

    // the rank of the recorded account, Any when the account is not an operator
    CommandPermission getLevel(const std::string &xuid) const;

    // the rank of a line without an account, Any for a name an account holds: only good enough for a server
    // that asks nobody to prove who they are
    CommandPermission getNameLevel(const std::string &name) const;

    // gives a line without an account to the verified one that comes with its name
    void bindXuid(const std::string &name, const std::string &xuid);

    std::vector<std::string> getNames() const;

    // an explicit grant goes to whoever holds the name now: the account on record is replaced, but never by
    // a name without one
    void addOp(const std::string &name, const std::string &xuid = std::string(),
               CommandPermission level = CommandPermission::GameDirectors);

    // the line of the name, whoever holds it
    void removeOp(const std::string &name);

    // the lines of one player: their account's, and the one of their name if no account holds it
    void removeOp(const std::string &name, const std::string &xuid);

    void reload();

private:
    struct Entry {
        std::string mXuid;
        CommandPermission mLevel = CommandPermission::GameDirectors;
    };

    void _record(const std::string &name, const Entry &entry);

    void _save() const;

    std::string mPath;
    std::unordered_map<std::string, Entry> mEntries;
};

// the file spelling of a rank; std::nullopt when the name is not one of any/gamedirectors/admin/host/owner
std::optional<std::string> opLevelName(CommandPermission level);

// the rank behind its file spelling; std::nullopt for an unknown name or internal
std::optional<CommandPermission> opLevelFromName(const std::string &name);
