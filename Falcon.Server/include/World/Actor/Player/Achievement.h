#pragma once

#include <string>
#include <vector>

// the vanilla achievements the server tracks; the client shows its own, this side exists to persist
// what a player earned and to let triggers ask for prerequisites
class Achievement {
public:
    struct Entry {
        const char *id;
        const char *title;
        std::vector<const char *> prerequisites;
    };

    static const std::vector<Entry> &all();

    static const Entry *entry(const std::string &id);
};
