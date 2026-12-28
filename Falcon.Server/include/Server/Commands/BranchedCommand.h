#pragma once

#include "Server/Commands/Command.h"
#include "Server/Commands/CommandArgument.h"
#include "Server/Commands/CommandPattern.h"

#include <concepts>
#include <functional>
#include <optional>
#include <string>
#include <tuple>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// a rule put on a branch, asked once the line is read and before the function runs; it tells the sender why it refuses
template<typename T>
concept CommandAttribute = requires(T &attribute, CommandOrigin &sender, const Command &command) {
    { attribute.allows(sender, command) } -> std::same_as<bool>;
};

// a permission node, for a whole command in place of its level or for one branch as an attribute: without it the
// client is not shown the command or the branch, and the line is refused
struct Permission {
    std::string mNode;
};

template<typename T>
concept BranchAttribute = CommandAttribute<T> || std::same_as<T, Permission>;

// a command written as the player types it, one function per branch
class BranchedCommand : public Command {
public:
    BranchedCommand(ServerNetworkHandler &handler, const std::string &name, const std::string &description,
                    const std::vector<std::string> &aliases = {});

    // for whoever holds the node: an operator does when nothing says otherwise. A template: {"alias"} fits it no more
    template<std::same_as<Permission> Node>
    BranchedCommand(ServerNetworkHandler &handler, const std::string &name, const std::string &description,
                    const Node &permission, const std::vector<std::string> &aliases = {})
            : BranchedCommand(handler, name, description, aliases) {
        setPermissionNode(permission.mNode);
    }

    BranchedCommand(const BranchedCommand &) = delete;
    BranchedCommand &operator=(const BranchedCommand &) = delete;

    bool execute(CommandOrigin &sender, const std::vector<std::string> &arguments) override;

    CommandPermission getRequiredPermission() const override;

    std::vector<CommandOverloadData> getOverloads() const override;

    std::vector<std::string> getOverloadPermissions() const override;

    std::string getVisibleUsage(const PermissionCheck &holds) const override;

private:
    template<typename Function>
    struct PatternOf : PatternOf<decltype(&Function::operator())> {};

    template<typename Function, typename... Args>
    struct PatternOf<bool (Function::*)(CommandOrigin &, Args...)> {
        using Type = CommandPattern<std::decay_t<Args>...>;
    };

    template<typename Function, typename... Args>
    struct PatternOf<bool (Function::*)(CommandOrigin &, Args...) const>
            : PatternOf<bool (Function::*)(CommandOrigin &, Args...)> {};

public:
    // the first branch that fits the line runs: branches are tried in the order they were added
    template<typename Function, BranchAttribute... Attributes>
    BranchedCommand &branch(typename PatternOf<Function>::Type pattern, Function function, Attributes... attributes) {
        _addBranch(pattern.text(), std::function(std::move(function)), std::move(attributes)...);
        return *this;
    }

protected:
    template<typename... Args, BranchAttribute... Attributes>
    void _addBranch(std::string_view text, std::function<bool(CommandOrigin &, Args...)> function,
                    Attributes... attributes) {
        static_assert((std::same_as<Attributes, Permission> + ... + 0) <= 1, "a branch takes one Permission");
        std::string node;
        (_takeNode(attributes, node), ...);
        _add(text, std::move(node), {&_describe<std::decay_t<Args>>...},
             [function = std::move(function), rules = std::tuple<Attributes...>(std::move(attributes)...)](
                     CommandOrigin &sender, const Command &command, const std::vector<CommandInput> &inputs) mutable {
                 std::tuple<std::optional<std::decay_t<Args>>...> values;
                 size_t index = 0;
                 const bool read = std::apply([&](auto &...value) { return (_read(inputs[index++], value) && ...); },
                                              values);
                 return read
                        && std::apply([&](auto &...rule) { return (_allows(rule, sender, command) && ...); }, rules)
                        && std::apply([&](auto &...value) { return function(sender, *std::move(value)...); }, values);
             });
    }

    ServerNetworkHandler &mHandler;

private:
    using Describer = CommandParamData (*)(const CommandPatternPart &part, const std::string &enumName);
    using Runner = std::function<bool(CommandOrigin &, const Command &, const std::vector<CommandInput> &)>;

    struct Part {
        CommandPatternPart mText;
        std::string mEnumName;
        // null for a word
        Describer mDescribe = nullptr;
    };

    struct Branch {
        std::vector<Part> mParts;
        std::string_view mText;
        Runner mRun;
        std::string mPermissionNode;
        // what a line is matched with, built on the first one: the item and block lists cost too much for every line
        std::optional<CommandOverloadData> mSyntax;
    };

    template<typename T>
    static CommandParamData _describe(const CommandPatternPart &part, const std::string &enumName) {
        const std::string name(part.mName);
        if (part.mType.find('|') != std::string_view::npos)
            return makeEnumParameter(name, enumName, _choices(part.mType), part.mOptional);
        if (part.mType == CommandPatternText::MESSAGE)
            return makeTypedParameter(name, CommandParamType::Message, part.mOptional);
        if constexpr (requires { CommandArgument<T>::values(); })
            return makeEnumParameter(name, CommandArgument<T>::ENUM_NAME, CommandArgument<T>::values(),
                                     part.mOptional);
        else
            return makeTypedParameter(name, CommandArgument<T>::TYPE, part.mOptional);
    }

    template<typename T>
    static bool _read(const CommandInput &input, std::optional<T> &out) {
        out = CommandArgument<T>::read(input);
        return out.has_value();
    }

    template<typename T>
    static void _takeNode(const T &attribute, std::string &node) {
        if constexpr (std::is_same_v<T, Permission>)
            node = attribute.mNode;
    }

    // the node was asked before the line was read
    template<typename T>
    static bool _allows(T &attribute, CommandOrigin &sender, const Command &command) {
        if constexpr (std::is_same_v<T, Permission>)
            return true;
        else
            return attribute.allows(sender, command);
    }

    static std::vector<std::string> _choices(std::string_view type);

    static CommandOverloadData _overload(const std::vector<Part> &parts);

    void _add(std::string_view text, std::string permissionNode, const std::vector<Describer> &describers, Runner run);

    std::string _enumName(const CommandPatternPart &part) const;

    std::vector<Branch> mBranches;
};

// a command whose methods carry their branch as a label: class TagCommand : public LabelledCommand<TagCommand>
template<typename T>
class LabelledCommand : public BranchedCommand {
protected:
    using Self = T;
    using Binder = void (*)(T &);

    LabelledCommand(ServerNetworkHandler &handler, const std::string &name, const std::string &description,
                    const std::vector<std::string> &aliases = {})
            : BranchedCommand(handler, name, description, aliases) {
        _bindLabels();
    }

    template<std::same_as<Permission> Node>
    LabelledCommand(ServerNetworkHandler &handler, const std::string &name, const std::string &description,
                    const Node &permission, const std::vector<std::string> &aliases = {})
            : BranchedCommand(handler, name, description, permission, aliases) {
        _bindLabels();
    }

    template<typename... Args, BranchAttribute... Attributes>
    void bind(CommandPattern<std::decay_t<Args>...> pattern, bool (T::*method)(CommandOrigin &, Args...),
              Attributes... attributes) {
        T &self = static_cast<T &>(*this);
        _addBranch(pattern.text(), std::function<bool(CommandOrigin &, Args...)>(
                [&self, method](CommandOrigin &sender, Args... arguments) {
                    return (self.*method)(sender, std::forward<Args>(arguments)...);
                }), std::move(attributes)...);
    }

    static bool label(Binder binder) {
        _labels().push_back(binder);
        return true;
    }

private:
    void _bindLabels() {
        for (const Binder binder: _labels())
            binder(static_cast<T &>(*this));
    }

    static std::vector<Binder> &_labels() {
        static std::vector<Binder> labels;
        return labels;
    }
};

// above a method of a LabelledCommand: the branch that runs it, then the attributes of that branch
#define FALCON_COMMAND(function, text, ...)                                                                            \
    static void _bind_##function(Self &self) {                                                                         \
        self.bind(text, &Self::function __VA_OPT__(,) __VA_ARGS__);                                                    \
    }                                                                                                                  \
    inline static const bool _labelled_##function = label(&_bind_##function);
