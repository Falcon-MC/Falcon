#include "Server/Localization.h"

#include "CommandTranslationsJson.h"
#include "Core/Json/Json.h"
#include "LanguageFiles.h"
#include "Scripting/BehaviorPackManager.h"
#include "Server/ServerPaths.h"
#include "Server/Translatable.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>

namespace {
    constexpr size_t MAX_RESOLVED_LOCALES = 256;
    constexpr int MAX_NESTED_MESSAGES = 8;

    std::string trim(const std::string &value) {
        size_t start = 0;
        size_t end = value.size();

        while (start < end && std::isspace((unsigned char) value[start]))
            ++start;
        while (end > start && std::isspace((unsigned char) value[end - 1]))
            --end;

        return value.substr(start, end - start);
    }

    std::string normalizeLocale(std::string_view locale) {
        std::string normalized(locale);
        for (char &character: normalized) {
            character = (char) std::tolower((unsigned char) character);
            if (character == '-')
                character = '_';
        }
        return normalized;
    }

    std::string languageOf(std::string_view locale) {
        const size_t separator = locale.find('_');
        return separator == std::string_view::npos ? std::string(locale) : std::string(locale.substr(0, separator));
    }

    std::string languageOf(const std::string &locale) {
        return languageOf(std::string_view(locale));
    }
}

std::string Localization::sServerLocale = Localization::DEFAULT_LOCALE;

Localization &Localization::getInstance() {
    static Localization instance;
    return instance;
}

Localization::Localization() {
    mLocaleNames.reserve(std::size(FalconLanguageData::kLanguages));
    mEmbedded.resize(std::size(FalconLanguageData::kLanguages));
    mEmbeddedSource.resize(std::size(FalconLanguageData::kLanguages), -1);

    for (size_t index = 0; index < std::size(FalconLanguageData::kLanguages); ++index) {
        const FalconLanguageData::EmbeddedLanguage &language = FalconLanguageData::kLanguages[index];
        mLocaleIds.emplace(normalizeLocale(language.mLocale), (LocaleId) index);
        mLocaleNames.push_back(language.mLocale);
        mEmbeddedSource[index] = (int32_t) index;
    }

    mFallbacks.resize(std::size(FalconLanguageData::kLanguages));
    _embeddedEntries(resolveLocale(DEFAULT_LOCALE));
}

Localization::~Localization() = default;

void Localization::loadPackTexts(const std::vector<BehaviorPack> &packs) {
    namespace fs = std::filesystem;
    mPackLanguages.clear();
    for (const BehaviorPack &pack: packs) {
        std::error_code error;
        const fs::path root = fs::path(pack.mPath) / "texts";
        for (fs::directory_iterator entry(root, error), end; !error && entry != end; entry.increment(error)) {
            if (!entry->is_regular_file(error) || entry->path().extension() != ".lang")
                continue;

            std::ifstream file(entry->path(), std::ios::binary);
            if (!file)
                continue;
            const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
            _mergeContent(mPackLanguages, normalizeLocale(entry->path().stem().string()), content);
        }
    }

    _loadOverrides(ServerPaths::file("languages"));
}

void Localization::_loadOverrides(const std::filesystem::path &directory) {
    namespace fs = std::filesystem;
    mDiskLanguages.clear();
    std::error_code error;
    for (fs::directory_iterator entry(directory, error), end; !error && entry != end; entry.increment(error)) {
        if (!entry->is_regular_file(error) || entry->path().extension() != ".lang")
            continue;

        std::ifstream file(entry->path(), std::ios::binary);
        if (!file)
            continue;
        const std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        _mergeContent(mDiskLanguages, normalizeLocale(entry->path().stem().string()), content);
    }
}

void Localization::_mergeContent(LocaleEntries &target, const std::string &locale, const std::string &content) {
    Entries &entries = target[locale];
    for (auto &[key, value]: _parse(content))
        entries.insert_or_assign(key, std::move(value));
}

uint32_t Localization::openSource() {
    return ++mOpenedSources;
}

void Localization::registerSource(const uint32_t source, const std::string &locale, const std::string &content) {
    mPluginSources[source].insert_or_assign(normalizeLocale(locale), _parse(content));
}

void Localization::unregisterSource(const uint32_t source) {
    mPluginSources.erase(source);
}

void Localization::setServerLocale(const std::string &locale) {
    sServerLocale = getInstance().hasLocale(locale) ? locale : std::string(DEFAULT_LOCALE);
}

const std::string &Localization::getServerLocale() {
    return sServerLocale;
}

std::string Localization::translate(const std::string &key, const std::vector<std::string> &parameters) const {
    return translate(sServerLocale, key, parameters);
}

bool Localization::hasLocale(const std::string &locale) const {
    return mLocaleIds.find(normalizeLocale(locale)) != mLocaleIds.end();
}

std::vector<std::string> Localization::getLocales() const {
    std::vector<std::string> locales = mLocaleNames;
    std::sort(locales.begin(), locales.end());
    return locales;
}

std::string Localization::getLanguageName(const std::string &locale) const {
    const LocaleId id = resolveLocale(locale);
    const Entries *entries = _embeddedEntries(id);
    if (entries == nullptr)
        return localeName(id);

    const auto name = entries->find(LANGUAGE_NAME_KEY);
    return name == entries->end() ? localeName(id) : name->second;
}

Localization::LocaleId Localization::resolveLocale(const std::string_view locale) const {
    if (locale.empty())
        return resolveLocale(DEFAULT_LOCALE);

    const auto cached = mResolvedLocales.find(locale);
    if (cached != mResolvedLocales.end())
        return cached->second;

    const std::string normalized = normalizeLocale(locale);
    LocaleId resolved = kInvalidLocale;
    if (const auto exact = mLocaleIds.find(normalized); exact != mLocaleIds.end())
        resolved = exact->second;

    if (resolved == kInvalidLocale) {
        // "fr_CA" style input for a locale we only ship as "fr_FR" (or vice versa)
        const std::string language = languageOf(normalized);
        for (size_t index = 0; index < mLocaleNames.size(); ++index) {
            if (languageOf(mLocaleNames[index]) == language) {
                resolved = (LocaleId) index;
                break;
            }
        }
    }

    if (resolved == kInvalidLocale)
        resolved = resolveLocale(DEFAULT_LOCALE);

    // the string comes from the client: only as many as a server could ever need are kept
    if (mResolvedLocales.size() < MAX_RESOLVED_LOCALES)
        mResolvedLocales.emplace(std::string(locale), resolved);
    return resolved;
}

const std::string &Localization::localeName(const LocaleId id) const {
    static const std::string empty;
    return id < mLocaleNames.size() ? mLocaleNames[id] : empty;
}

const std::vector<Localization::LocaleId> &Localization::fallbackChain(const LocaleId id) const {
    if (id >= mLocaleNames.size())
        return fallbackChain(resolveLocale(DEFAULT_LOCALE));

    std::unique_ptr<std::vector<LocaleId>> &chain = mFallbacks[id];
    if (chain != nullptr)
        return *chain;

    auto built = std::make_unique<std::vector<LocaleId>>();
    built->push_back(id);
    const std::string language = languageOf(mLocaleNames[id]);
    if (LocaleId sibling = resolveLocale(language + "_" + language); sibling != id && sibling != kInvalidLocale)
        built->push_back(sibling);
    else {
        for (size_t index = 0; index < mLocaleNames.size(); ++index) {
            if (index != id && languageOf(mLocaleNames[index]) == language) {
                built->push_back((LocaleId) index);
                break;
            }
        }
    }

    if (const auto english = mLocaleIds.find(normalizeLocale(DEFAULT_LOCALE)); english != mLocaleIds.end() && english->second != id
        && std::find(built->begin(), built->end(), english->second) == built->end())
        built->push_back(english->second);

    chain = std::move(built);
    return *chain;
}

const Localization::Entries *Localization::_embeddedEntries(const LocaleId id) const {
    if (id >= mLocaleNames.size())
        return nullptr;

    std::unique_ptr<Entries> &entries = mEmbedded[id];
    if (entries != nullptr)
        return entries.get();

    entries = std::make_unique<Entries>(_parse(FalconLanguageData::kLanguages[mEmbeddedSource[id]].mContent));

    if (mCommandTranslations == nullptr) {
        mCommandTranslations = json::parse(FalconLanguageData::kCommandTranslationsJson);
        if (mCommandTranslations == nullptr || !mCommandTranslations->isObject())
            mCommandTranslations = std::make_unique<json::Value>();
    }

    if (const json::Value *texts = mCommandTranslations->get(mLocaleNames[id]); texts != nullptr && texts->isObject()) {
        for (const std::string &key: texts->mKeys)
            entries->emplace(key, texts->get(key)->string());
    }

    return entries.get();
}

std::string Localization::translate(const LocaleId locale, const std::string_view key,
                                     const std::span<const std::string_view> parameters) const {
    const std::string *text = _findText(locale, key);
    if (text == nullptr)
        text = _findText(resolveLocale(DEFAULT_LOCALE), key);

    return _format(locale, text == nullptr ? std::string_view(key) : std::string_view(*text), parameters);
}

std::string Localization::translate(const std::string &locale, const std::string &key,
                                    const std::vector<std::string> &parameters) const {
    std::vector<std::string_view> views(parameters.begin(), parameters.end());
    return translate(resolveLocale(locale), key, views);
}

std::string Localization::translateAdded(const LocaleId locale, const std::string &text) const {
    for (const LocaleId candidate: fallbackChain(locale)) {
        if (const std::string *added = _findAdded(candidate, text); added != nullptr)
            return _format(locale, *added, {});
    }
    return text;
}

std::string Localization::resolveTranslatable(const Translatable &translatable, const LocaleId locale) const {
    return _resolveTranslatable(translatable, locale, 0);
}

std::vector<std::string> Localization::clientParameters(const Translatable &translatable, const LocaleId locale) const {
    std::vector<std::string> parameters;
    parameters.reserve(translatable.mParams.size());
    for (const TranslatableParam &param: translatable.mParams) {
        if (param.mNested == nullptr)
            parameters.push_back(param.mText);
        else if (param.mNested->mClientSide)
            parameters.push_back("%" + param.mNested->mKey);
        else
            parameters.push_back(resolveTranslatable(*param.mNested, locale));
    }
    return parameters;
}

std::string Localization::_resolveTranslatable(const Translatable &translatable, const LocaleId locale,
                                                const int depth) const {
    if (depth > MAX_NESTED_MESSAGES)
        return translatable.mKey;

    std::vector<std::string> storage;
    std::vector<std::string_view> parameters;
    storage.reserve(translatable.mParams.size());
    parameters.reserve(translatable.mParams.size());
    for (const TranslatableParam &param: translatable.mParams) {
        storage.push_back(param.mNested == nullptr ? param.mText : _resolveTranslatable(*param.mNested, locale, depth + 1));
        parameters.push_back(storage.back());
    }

    return translate(locale, translatable.mKey, parameters);
}

std::string Localization::_inlineKey(const LocaleId locale, const std::string_view text, const size_t start,
                                     size_t &end) const {
    end = start;
    while (end < text.size()
           && (std::isalnum((unsigned char) text[end]) || text[end] == '.' || text[end] == '_' || text[end] == '-'))
        ++end;

    while (end > start && text[end - 1] == '.')
        --end;

    if (end == start)
        return std::string();

    const std::string key(text.substr(start, end - start));
    const std::string *found = _findText(locale, key);
    if (found == nullptr)
        found = _findText(resolveLocale(DEFAULT_LOCALE), key);
    return found == nullptr ? std::string() : *found;
}

const std::string *Localization::_findText(const LocaleId id, const std::string_view key) const {
    for (const LocaleId candidate: fallbackChain(id)) {
        if (const std::string *added = _findAdded(candidate, key); added != nullptr)
            return added;

        if (const Entries *embedded = _embeddedEntries(candidate); embedded != nullptr) {
            if (const auto text = embedded->find(key); text != embedded->end())
                return &text->second;
        }
    }

    return nullptr;
}

const std::string *Localization::_findAdded(const LocaleId id, const std::string_view key) const {
    // the disk, pack and plugin texts are kept by normalized locale, the registry keeps the canonical case
    const std::string name = normalizeLocale(localeName(id));

    if (const auto disk = mDiskLanguages.find(name); disk != mDiskLanguages.end()) {
        if (const auto text = disk->second.find(key); text != disk->second.end())
            return &text->second;
    }

    if (const auto pack = mPackLanguages.find(name); pack != mPackLanguages.end()) {
        if (const auto text = pack->second.find(key); text != pack->second.end())
            return &text->second;
    }

    for (const auto &[source, languages]: mPluginSources) {
        if (const auto plugin = languages.find(name); plugin != languages.end()) {
            if (const auto text = plugin->second.find(key); text != plugin->second.end())
                return &text->second;
        }
    }

    return nullptr;
}

Localization::Entries Localization::_parse(const std::string &content) {
    Entries entries;
    size_t position = content.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;

    while (position < content.size()) {
        size_t end = content.find('\n', position);
        if (end == std::string::npos)
            end = content.size();

        std::string line = content.substr(position, end - position);
        position = end + 1;

        const size_t comment = line.find("\t#");
        if (comment != std::string::npos)
            line = line.substr(0, comment);

        line = trim(line);
        if (line.empty() || line[0] == '#')
            continue;

        const size_t separator = line.find('=');
        if (separator == std::string::npos)
            continue;

        entries[trim(line.substr(0, separator))] = line.substr(separator + 1);
    }

    return entries;
}

std::string Localization::_format(const LocaleId locale, const std::string_view text,
                                  const std::span<const std::string_view> parameters, const bool expandKeys) const {
    std::string result;
    result.reserve(text.size());
    size_t nextParameter = 0;

    for (size_t index = 0; index < text.size(); ++index) {
        if (text[index] != '%' || index + 1 >= text.size()) {
            result += text[index];
            continue;
        }

        if (text[index + 1] == '%') {
            result += '%';
            ++index;
            continue;
        }

        if (text[index + 1] == 's' || text[index + 1] == 'd') {
            if (nextParameter < parameters.size())
                result += parameters[nextParameter];
            ++nextParameter;
            ++index;
            continue;
        }

        size_t cursor = index + 1;
        size_t number = 0;
        while (cursor < text.size() && std::isdigit((unsigned char) text[cursor])) {
            number = number * 10 + (size_t) (text[cursor] - '0');
            ++cursor;
        }

        if (cursor > index + 1 && cursor + 1 < text.size() && text[cursor] == '$'
            && (text[cursor + 1] == 's' || text[cursor + 1] == 'd') && number >= 1) {
            if (number <= parameters.size())
                result += parameters[number - 1];
            index = cursor + 1;
            continue;
        }

        if (!expandKeys) {
            result += text[index];
            continue;
        }

        size_t keyEnd = 0;
        const std::string inlineText = _inlineKey(locale, text, index + 1, keyEnd);
        if (!inlineText.empty()) {
            result += _format(locale, inlineText, parameters, false);
            index = keyEnd - 1;
            continue;
        }

        result += text[index];
    }

    return result;
}
