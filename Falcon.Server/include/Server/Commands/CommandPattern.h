#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

template<typename T>
struct CommandArgument;

// one piece of a branch: the word add, <name: string> or [amount: int]
struct CommandPatternPart {
    std::string_view mName;
    // empty for a word
    std::string_view mType;
    bool mOptional = false;

    constexpr bool isWord() const {
        return mType.empty();
    }
};

namespace CommandPatternText {
    // the rest of the line as typed, a std::string for the function
    inline constexpr std::string_view MESSAGE = "message";

    constexpr std::string_view trim(std::string_view text) {
        while (!text.empty() && text.front() == ' ')
            text.remove_prefix(1);
        while (!text.empty() && text.back() == ' ')
            text.remove_suffix(1);
        return text;
    }

    // the next piece of the text, taken off its front; false at the end
    constexpr bool next(std::string_view &text, CommandPatternPart &out) {
        text = trim(text);
        if (text.empty())
            return false;

        const char open = text.front();
        if (open != '<' && open != '[') {
            const std::string_view word = text.substr(0, text.find(' '));
            if (word.find_first_of("<>[]:|") != std::string_view::npos)
                throw "a word of the command holds one of < > [ ] : |";
            out = {word, {}, false};
            text.remove_prefix(word.size());
            return true;
        }

        const size_t end = text.find(open == '<' ? '>' : ']');
        const size_t colon = text.find(':');
        if (end == std::string_view::npos || colon == std::string_view::npos || colon > end)
            throw "a parameter is written <name: type> or [name: type]";
        out = {trim(text.substr(1, colon - 1)), trim(text.substr(colon + 1, end - colon - 1)), open == '['};
        if (out.mName.empty() || out.mType.empty())
            throw "a parameter needs a name and a type";
        text.remove_prefix(end + 1);
        return true;
    }
}

template<typename T>
struct IsOptionalArgument : std::false_type {};

template<typename T>
struct IsOptionalArgument<std::optional<T>> : std::true_type {};

// the text of a branch, checked against the parameters of its function while compiling
template<typename... Args>
class CommandPattern {
public:
    consteval CommandPattern(const char *text) : mText(text) {
        using Accepts = bool (*)(std::string_view);
        const Accepts accepts[] = {&_accepts<Args>..., nullptr};
        const bool optional[] = {IsOptionalArgument<Args>::value..., false};

        size_t count = 0;
        bool optionalSeen = false;
        bool messageSeen = false;
        CommandPatternPart part;
        for (std::string_view rest = mText; CommandPatternText::next(rest, part);) {
            if (messageSeen)
                throw "a message takes the rest of the line: nothing may follow it";
            if (optionalSeen && !part.mOptional)
                throw "only optional parameters may follow an optional one";
            if (part.isWord())
                continue;
            if (count >= sizeof...(Args))
                throw "the text has more parameters than the function";
            if (!accepts[count](part.mType))
                throw "unknown type name, or not the one of this function parameter";
            if (optional[count] != part.mOptional)
                throw "[x: type] goes with std::optional, <x: type> without";
            optionalSeen = part.mOptional;
            messageSeen = part.mType == CommandPatternText::MESSAGE;
            ++count;
        }
        if (count != sizeof...(Args))
            throw "the function has more parameters than the text";
    }

    constexpr std::string_view text() const {
        return mText;
    }

private:
    template<typename T>
    static constexpr bool _accepts(std::string_view type) {
        // a|b|c is one of the words, as text
        if (type.find('|') != std::string_view::npos || type == CommandPatternText::MESSAGE)
            return std::is_same_v<T, std::string> || std::is_same_v<T, std::optional<std::string>>;
        return type == CommandArgument<T>::NAME;
    }

    std::string_view mText;
};
