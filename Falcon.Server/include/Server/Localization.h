#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct BehaviorPack;
struct Translatable;
namespace json {
    class Value;
}

class Localization {
public:
    using LocaleId = uint16_t;
    static constexpr LocaleId kInvalidLocale = 0xFFFF;

    static constexpr const char *DEFAULT_LOCALE = "en_US";

    static constexpr const char *LANGUAGE_NAME_KEY = "language.name";

    static Localization &getInstance();

    // also loads languages/*.lang overrides from the server root (highest priority)
    void loadPackTexts(const std::vector<BehaviorPack> &packs);

    // a plugin's own .lang texts: it opens one source for them all, and the same language again replaces the first
    // one. Packs and the server's languages folder go before them, the first source opened before the others
    uint32_t openSource();
    void registerSource(uint32_t source, const std::string &locale, const std::string &content);
    void unregisterSource(uint32_t source);

    static void setServerLocale(const std::string &locale);

    static const std::string &getServerLocale();

    // canonical uint16 id ("fr-ca"/"FR_FR" -> fr_CA), cached: prefer these on hot paths;
    // the string overloads below delegate and stay for compatibility
    LocaleId resolveLocale(std::string_view locale) const;
    const std::string &localeName(LocaleId id) const;
    // id first, then the language's main locale (fr_CA -> fr_FR), then en_US
    const std::vector<LocaleId> &fallbackChain(LocaleId id) const;

    std::string translate(LocaleId locale, std::string_view key,
                          std::span<const std::string_view> parameters = {}) const;

    // the whole message in one language, nested ones included
    std::string resolveTranslatable(const Translatable &translatable, LocaleId locale) const;
    // what a message the client translates is sent with: raw texts, %keys for its own nested ones, and
    // the server's nested ones already in the language
    std::vector<std::string> clientParameters(const Translatable &translatable, LocaleId locale) const;

    std::string translate(const std::string &locale, const std::string &key,
                          const std::vector<std::string> &parameters = {}) const;

    std::string translate(const std::string &key, const std::vector<std::string> &parameters = {}) const;

    // text itself unless it is a key the languages folder, a pack or a plugin has a text for: the client translates
    // the game's own keys, in more languages than the server
    std::string translateAdded(LocaleId locale, const std::string &text) const;

    bool hasLocale(const std::string &locale) const;

    std::vector<std::string> getLocales() const;

    std::string getLanguageName(const std::string &locale) const;

    ~Localization();

private:
    struct TransparentStringHash {
        using is_transparent = void;

        size_t operator()(std::string_view value) const {
            // FNV-1a on the raw bytes: std::hash's std::string specialization and its
            // string_view one are not guaranteed identical, transparency needs one function
            size_t hash = 14695981039346656037ULL;
            for (const char character: value) {
                hash ^= (unsigned char) character;
                hash *= 1099511628211ULL;
            }
            return hash;
        }
    };

    using Entries = std::unordered_map<std::string, std::string, TransparentStringHash, std::equal_to<>>;
    using LocaleEntries = std::unordered_map<std::string, Entries, TransparentStringHash, std::equal_to<>>;

    Localization();

    const Entries *_embeddedEntries(LocaleId id) const;
    const std::string *_findText(LocaleId id, std::string_view key) const;
    const std::string *_findAdded(LocaleId id, std::string_view key) const;

    std::string _resolveTranslatable(const Translatable &translatable, LocaleId locale, int depth) const;

    void _loadOverrides(const std::filesystem::path &directory);

    static void _mergeContent(LocaleEntries &target, const std::string &locale, const std::string &content);

    static Entries _parse(const std::string &content);

    // an inline %key is expanded once, with the same parameters: "§2%commands.help.header" keeps its page numbers
    std::string _format(LocaleId locale, std::string_view text, std::span<const std::string_view> parameters,
                        bool expandKeys = true) const;

    std::string _inlineKey(LocaleId locale, std::string_view text, size_t start, size_t &end) const;

    // index-aligned: canonical name, id lookup, lazy embedded entries, index into kLanguages, fallback chain
    std::vector<std::string> mLocaleNames;
    std::unordered_map<std::string, LocaleId, TransparentStringHash, std::equal_to<>> mLocaleIds;
    mutable std::vector<std::unique_ptr<Entries>> mEmbedded;
    std::vector<int32_t> mEmbeddedSource;
    mutable std::vector<std::unique_ptr<std::vector<LocaleId>>> mFallbacks;
    mutable std::unique_ptr<json::Value> mCommandTranslations;
    // raw input -> id: players keep their login string, resolveLocale must stay O(1) on it
    mutable std::unordered_map<std::string, LocaleId, TransparentStringHash, std::equal_to<>> mResolvedLocales;

    LocaleEntries mPackLanguages;
    LocaleEntries mDiskLanguages;
    std::map<uint32_t, LocaleEntries> mPluginSources;
    uint32_t mOpenedSources = 0;

    static std::string sServerLocale;
};
