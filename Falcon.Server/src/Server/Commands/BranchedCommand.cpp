#include "Server/Commands/BranchedCommand.h"

#include "Server/Commands/CommandSyntax.h"

#include <algorithm>

BranchedCommand::BranchedCommand(ServerNetworkHandler &handler, const std::string &name,
                                 const std::string &description, const std::vector<std::string> &aliases)
        : Command(name, description, "", aliases), mHandler(handler) {}

CommandPermission BranchedCommand::getRequiredPermission() const {
    return getPermissionNode().empty() ? Command::getRequiredPermission() : CommandPermission::Any;
}

std::vector<std::string> BranchedCommand::_choices(std::string_view type) {
    std::vector<std::string> values;
    while (true) {
        const size_t end = type.find('|');
        values.emplace_back(CommandPatternText::trim(type.substr(0, end)));
        if (end == std::string_view::npos)
            return values;
        type.remove_prefix(end + 1);
    }
}

CommandOverloadData BranchedCommand::_overload(const std::vector<Part> &parts) {
    CommandOverloadData overload;
    for (const Part &part: parts) {
        const std::string name(part.mText.mName);
        overload.mParameters.push_back(part.mText.isWord() ? makeEnumParameter(name, part.mEnumName, {name})
                                                           : part.mDescribe(part.mText, part.mEnumName));
    }
    return overload;
}

std::string BranchedCommand::_enumName(const CommandPatternPart &part) const {
    if (!part.isWord() && part.mType.find('|') == std::string_view::npos)
        return "";

    // the client shares enums by name: other values under the same one need another name
    const std::string base = mName + "_" + std::string(part.mName);
    std::string name = base;
    for (size_t suffix = 2;; ++suffix) {
        const bool taken = std::any_of(mBranches.begin(), mBranches.end(), [&](const Branch &branch) {
            return std::any_of(branch.mParts.begin(), branch.mParts.end(), [&](const Part &other) {
                return other.mEnumName == name && other.mText.mType != part.mType;
            });
        });
        if (!taken)
            return name;
        name = base + std::to_string(suffix);
    }
}

void BranchedCommand::_add(std::string_view text, std::string permissionNode,
                           const std::vector<Describer> &describers, Runner run) {
    Branch branch;
    size_t index = 0;
    CommandPatternPart part;
    for (std::string_view rest = text; CommandPatternText::next(rest, part);)
        branch.mParts.push_back({part, _enumName(part), part.isWord() ? nullptr : describers[index++]});
    branch.mRun = std::move(run);
    branch.mText = text;
    branch.mPermissionNode = std::move(permissionNode);
    mBranches.push_back(std::move(branch));
    mUsage = getVisibleUsage([](const std::string &) { return true; });
}

std::string BranchedCommand::getVisibleUsage(const PermissionCheck &holds) const {
    std::string usage;
    for (const Branch &branch: mBranches) {
        if (!branch.mPermissionNode.empty() && !holds(branch.mPermissionNode))
            continue;
        usage += (usage.empty() ? "/" : " | /") + mName;
        if (!branch.mText.empty())
            usage += " " + std::string(branch.mText);
    }
    return usage;
}

std::vector<std::string> BranchedCommand::getOverloadPermissions() const {
    std::vector<std::string> nodes;
    nodes.reserve(mBranches.size());
    for (const Branch &branch: mBranches)
        nodes.push_back(branch.mPermissionNode);
    return nodes;
}

std::vector<CommandOverloadData> BranchedCommand::getOverloads() const {
    std::vector<CommandOverloadData> overloads;
    overloads.reserve(mBranches.size());
    for (const Branch &branch: mBranches)
        overloads.push_back(_overload(branch.mParts));
    return overloads;
}

bool BranchedCommand::execute(CommandOrigin &sender, const std::vector<std::string> &arguments) {
    std::vector<std::string> tokens = {mName};
    tokens.insert(tokens.end(), arguments.begin(), arguments.end());

    bool refused = false;
    for (Branch &branch: mBranches) {
        if (!branch.mSyntax.has_value())
            branch.mSyntax = _overload(branch.mParts);
        const std::optional<std::vector<size_t>> starts = CommandSyntax::match(*branch.mSyntax, tokens);
        if (!starts.has_value())
            continue;
        if (!branch.mPermissionNode.empty() && !sender.hasPermission(branch.mPermissionNode)) {
            refused = true;
            continue;
        }

        std::vector<CommandInput> inputs;
        for (size_t index = 0; index < branch.mParts.size(); ++index) {
            if (!branch.mParts[index].mText.isWord())
                inputs.push_back({mHandler, sender, *this, branch.mSyntax->mParameters[index], tokens,
                                  (*starts)[index]});
        }
        return branch.mRun(sender, *this, inputs);
    }

    if (refused)
        sender.sendTranslation("commands.generic.error.permissions", {mName});
    else
        sendUsageError(sender);
    return false;
}
