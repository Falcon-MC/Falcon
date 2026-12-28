#include "Server/Commands/TimeCommand.h"

#include "Network/ServerNetworkHandler.h"
#include "World/Level/Level.h"
#include "World/Level/World.h"

#include <unordered_map>

TimeCommand::TimeCommand(ServerNetworkHandler &handler)
        : LabelledCommand(handler, "time", "commands.time.description") {}

bool TimeCommand::add(CommandOrigin &sender, int64_t amount) {
    World &world = mHandler.getWorldOf(sender.getLevel());
    world.getOverworld().addTime(amount);
    mHandler.broadcastWorldTime(world);
    sender.sendTranslation("commands.time.added", {std::to_string(amount)});
    return true;
}

bool TimeCommand::set(CommandOrigin &sender, Ranged<0> amount) {
    World &world = mHandler.getWorldOf(sender.getLevel());
    Level &level = world.getOverworld();
    level.setTime(amount);
    mHandler.broadcastWorldTime(world);
    sender.sendTranslation("commands.time.set", {std::to_string(level.getDayTime())});
    return true;
}

bool TimeCommand::setNamed(CommandOrigin &sender, const std::string &time) {
    static const std::unordered_map<std::string, int64_t> TIMES = {
            {"day", 1000}, {"noon", 6000}, {"sunset", 12000}, {"night", 13000}, {"midnight", 18000}, {"sunrise", 23000}};
    return set(sender, Ranged<0>(TIMES.at(time)));
}

bool TimeCommand::query(CommandOrigin &sender, const std::string &query) {
    const Level &level = mHandler.getWorldOf(sender.getLevel()).getOverworld();
    if (query == "daytime")
        sender.sendTranslation("commands.time.query.daytime", {std::to_string(level.getDayTime())});
    else if (query == "gametime")
        sender.sendTranslation("commands.time.query.gametime", {std::to_string(level.getTime())});
    else
        sender.sendTranslation("commands.time.query.day", {std::to_string(level.getTime() / Level::TICKS_PER_DAY)});
    return true;
}

bool TimeCommand::start(CommandOrigin &sender) {
    return setDaylightCycle(sender, "true");
}

bool TimeCommand::stop(CommandOrigin &sender) {
    return setDaylightCycle(sender, "false");
}

bool TimeCommand::setDaylightCycle(CommandOrigin &sender, const std::string &running) {
    mHandler.changeGameRule(mHandler.getWorldOf(sender.getLevel()), "dodaylightcycle", running);
    sender.sendTranslation("commands.gamerule.success", {"dodaylightcycle", running});
    return true;
}
