#pragma once

#include <string>
#include <unordered_map>
#include <vector>

// one operator per line: the last recorded name, then a tab and the verified xuid
class OpList {
public:
    explicit OpList(const std::string &path);

    bool isOp(const std::string &xuid) const;

    std::vector<std::string> getNames() const;

    // an explicit grant goes to whoever holds the name now: the account on record is replaced
    void addOp(const std::string &name, const std::string &xuid = std::string());

    void removeOp(const std::string &name, const std::string &xuid = {});

    void reload();

private:
    void _save() const;

    std::string mPath;
    std::unordered_map<std::string, std::string> mNames;
};
