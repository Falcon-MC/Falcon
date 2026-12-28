#include "Server/Commands/TagCommand.h"

#include "World/Actor/Player/ServerPlayer.h"

TagCommand::TagCommand(ServerNetworkHandler &handler)
        : LabelledCommand(handler, "tag", "commands.tag.description") {}

bool TagCommand::add(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const std::string &name) {
    std::vector<ServerPlayer *> changed;
    for (ServerPlayer *target: targets) {
        if (target->addTag(name))
            changed.push_back(target);
    }

    if (changed.empty())
        sender.sendTranslation("commands.tag.add.failed", {});
    else if (changed.size() == 1)
        sender.sendTranslation("commands.tag.add.success.single", {name, changed[0]->getName()});
    else
        sender.sendTranslation("commands.tag.add.success.multiple", {name, std::to_string(changed.size())});
    return !changed.empty();
}

bool TagCommand::remove(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets, const std::string &name) {
    std::vector<ServerPlayer *> changed;
    for (ServerPlayer *target: targets) {
        if (target->removeTag(name))
            changed.push_back(target);
    }

    if (changed.empty())
        sender.sendTranslation("commands.tag.remove.failed", {});
    else if (changed.size() == 1)
        sender.sendTranslation("commands.tag.remove.success.single", {name, changed[0]->getName()});
    else
        sender.sendTranslation("commands.tag.remove.success.multiple", {name, std::to_string(changed.size())});
    return !changed.empty();
}

bool TagCommand::list(CommandOrigin &sender, const std::vector<ServerPlayer *> &targets) {
    std::string tags;
    size_t count = 0;
    for (const ServerPlayer *target: targets) {
        for (const std::string &tag: target->getTags()) {
            if (!tags.empty())
                tags += ", ";
            tags += tag;
            ++count;
        }
    }

    if (targets.size() == 1) {
        if (count == 0)
            sender.sendTranslation("commands.tag.list.single.empty", {targets[0]->getName()});
        else
            sender.sendTranslation("commands.tag.list.single.success",
                                   {targets[0]->getName(), std::to_string(count), tags});
    } else if (count == 0) {
        sender.sendTranslation("commands.tag.list.multiple.empty", {std::to_string(targets.size())});
    } else {
        sender.sendTranslation("commands.tag.list.multiple.success",
                               {std::to_string(targets.size()), std::to_string(count), tags});
    }
    return true;
}
