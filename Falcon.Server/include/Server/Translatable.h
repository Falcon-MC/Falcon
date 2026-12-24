#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

struct Translatable;

// one parameter of a Translatable: raw text or a nested translatable
struct TranslatableParam {
    std::string mText;
    std::shared_ptr<const Translatable> mNested;

    TranslatableParam() = default;

    explicit TranslatableParam(std::string text)
        : mText(std::move(text)) {}

    explicit TranslatableParam(Translatable &&nested);
};

// a message keyed by a translation key; mClientSide marks a vanilla key the client
// resolves itself (sent as TextPacket::Translation), anything else resolves server-side
// in the recipient's locale
struct Translatable {
    std::string mKey;
    std::vector<TranslatableParam> mParams;
    bool mClientSide = false;

    static Translatable vanilla(std::string key, std::vector<TranslatableParam> params = {}) {
        Translatable translatable;
        translatable.mKey = std::move(key);
        translatable.mParams = std::move(params);
        translatable.mClientSide = true;
        return translatable;
    }

    static Translatable server(std::string key, std::vector<TranslatableParam> params = {}) {
        Translatable translatable;
        translatable.mKey = std::move(key);
        translatable.mParams = std::move(params);
        return translatable;
    }

    static TranslatableParam raw(std::string text) {
        return TranslatableParam(std::move(text));
    }

    // inside a vanilla message the client only gets the key of a nested vanilla one, not its parameters
    static TranslatableParam nested(Translatable translatable) {
        return TranslatableParam(std::move(translatable));
    }
};

inline TranslatableParam::TranslatableParam(Translatable &&nested)
    : mNested(std::make_shared<const Translatable>(std::move(nested))) {}
