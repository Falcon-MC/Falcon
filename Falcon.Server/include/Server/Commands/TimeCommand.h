#pragma once

#include "Server/Commands/BranchedCommand.h"

class TimeCommand : public LabelledCommand<TimeCommand> {
public:
    explicit TimeCommand(ServerNetworkHandler &handler);

    FALCON_COMMAND(add, "add <amount: int>")
    bool add(CommandOrigin &sender, int64_t amount);

    FALCON_COMMAND(set, "set <amount: int>")
    bool set(CommandOrigin &sender, Ranged<0> amount);

    FALCON_COMMAND(setNamed, "set <time: day|night|midnight|noon|sunrise|sunset>")
    bool setNamed(CommandOrigin &sender, const std::string &time);

    FALCON_COMMAND(query, "query <query: daytime|gametime|day>")
    bool query(CommandOrigin &sender, const std::string &query);

    FALCON_COMMAND(start, "start")
    bool start(CommandOrigin &sender);

    FALCON_COMMAND(stop, "stop")
    bool stop(CommandOrigin &sender);

private:
    bool setDaylightCycle(CommandOrigin &sender, const std::string &running);
};
