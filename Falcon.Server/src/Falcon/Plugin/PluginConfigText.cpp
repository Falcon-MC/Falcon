#include "Falcon/Plugin/PluginConfigText.h"

#include "Core/Json/Json.h"

#include <toml++/toml.hpp>
#include <yaml.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {
    // below the limit of json::Parser: what is read can always be written again
    constexpr size_t MAX_DEPTH = 100;
    // a few yaml aliases of each other are enough to ask for more than the memory holds
    constexpr size_t MAX_JSON_BYTES = 4 * 1024 * 1024;

    struct ReadError : std::runtime_error {
        ReadError(const std::string &message, size_t line) : std::runtime_error(message), mLine(line) {}

        size_t mLine;
    };

    struct WriteError : std::runtime_error {
        WriteError(const std::string &message, std::string path)
                : std::runtime_error(message), mPath(std::move(path)) {}

        std::string mPath;
    };

    std::string numberText(double value) {
        // the shortest text that gives the same number back
        char text[32];
        for (int precision = 15; precision <= 17; ++precision) {
            std::snprintf(text, sizeof(text), "%.*g", precision, value);
            if (std::strtod(text, nullptr) == value)
                break;
        }
        const std::string result = text;
        return result.find_first_of(".e") == std::string::npos ? result + ".0" : result;
    }

    // writes the values in the order they are read, and keeps the line of each
    class JsonOutput {
    public:
        void scalar(std::string_view json, size_t line) {
            _begin(line);
            mText += json;
            if (mText.size() > MAX_JSON_BYTES)
                throw ReadError("the file holds too much", line);
        }

        void string(const std::string &value, size_t line) {
            scalar(json::quote(value), line);
        }

        void number(double value, size_t line) {
            if (!std::isfinite(value))
                throw ReadError("expected a finite number", line);
            scalar(numberText(value), line);
        }

        void key(const std::string &name) {
            _separate();
            mText += json::quote(name) + ":";
            mAfterKey = true;
        }

        void open(char bracket, size_t line) {
            if (++mDepth > MAX_DEPTH)
                throw ReadError("too many lists and maps in each other", line);
            scalar(std::string_view(&bracket, 1), line);
            mFirst = true;
        }

        void close(char bracket) {
            --mDepth;
            mText += bracket;
            mFirst = false;
        }

        std::string finish() const {
            std::string result = "{\"value\":" + mText + ",\"lines\":[";
            for (size_t index = 0; index < mLines.size(); ++index)
                result += (index == 0 ? "" : ",") + std::to_string(mLines[index]);
            return result + "]}";
        }

    private:
        void _separate() {
            if (!mFirst)
                mText += ",";
            mFirst = false;
        }

        void _begin(size_t line) {
            if (!mAfterKey)
                _separate();
            mAfterKey = false;
            mLines.push_back(line);
        }

        std::string mText;
        std::vector<size_t> mLines;
        size_t mDepth = 0;
        bool mFirst = true;
        bool mAfterKey = false;
    };

    // a value without quotes, by the rules of yaml 1.2: as json, none for a text
    std::optional<std::string> plainValue(const std::string &text) {
        if (text.empty() || text == "~" || text == "null" || text == "Null" || text == "NULL")
            return "null";
        if (text == "true" || text == "True" || text == "TRUE")
            return "true";
        if (text == "false" || text == "False" || text == "FALSE")
            return "false";

        const bool negative = text[0] == '-';
        const bool sign = negative || text[0] == '+';
        const std::string digits = text.substr(sign ? 1 : 0);
        const bool hexadecimal = !sign && digits.size() > 2 && digits[0] == '0' && digits[1] == 'x';
        const std::string_view whole = std::string_view(digits).substr(hexadecimal ? 2 : 0);
        if (!whole.empty() && whole.find_first_not_of(hexadecimal ? "0123456789abcdefABCDEF" : "0123456789")
                                      == std::string_view::npos) {
            const std::string signedDigits = (negative ? "-" : "") + std::string(whole);
            int64_t value = 0;
            const auto read = std::from_chars(signedDigits.data(), signedDigits.data() + signedDigits.size(), value,
                                              hexadecimal ? 16 : 10);
            // one too large stays a text: a double would change its digits
            if (read.ec != std::errc())
                return std::nullopt;
            return std::to_string(value);
        }

        size_t position = 0;
        const auto skipDigits = [&] {
            const size_t start = position;
            while (position < digits.size() && digits[position] >= '0' && digits[position] <= '9')
                ++position;
            return position - start;
        };
        size_t count = skipDigits();
        if (position < digits.size() && digits[position] == '.') {
            ++position;
            count += skipDigits();
        }
        if (count == 0)
            return std::nullopt;
        if (position < digits.size() && (digits[position] == 'e' || digits[position] == 'E')) {
            ++position;
            if (position < digits.size() && (digits[position] == '-' || digits[position] == '+'))
                ++position;
            if (skipDigits() == 0)
                return std::nullopt;
        }
        if (position != digits.size())
            return std::nullopt;
        const double value = std::strtod(text.c_str(), nullptr);
        return std::isfinite(value) ? std::optional(numberText(value)) : std::nullopt;
    }

    // the one document of a yaml text
    class YamlDocument {
    public:
        explicit YamlDocument(const std::string &text) {
            yaml_parser_t parser;
            if (!yaml_parser_initialize(&parser))
                throw std::bad_alloc();
            const std::unique_ptr<yaml_parser_t, decltype(&yaml_parser_delete)> owner(&parser, &yaml_parser_delete);
            yaml_parser_set_input_string(&parser, reinterpret_cast<const unsigned char *>(text.data()), text.size());
            _load(parser, mDocument);
            if (root() == nullptr)
                return;
            yaml_document_t next;
            try {
                _load(parser, next);
            } catch (...) {
                yaml_document_delete(&mDocument);
                throw;
            }
            const yaml_node_t *second = yaml_document_get_root_node(&next);
            const size_t line = second == nullptr ? 0 : lineOf(*second);
            yaml_document_delete(&next);
            if (line == 0)
                return;
            yaml_document_delete(&mDocument);
            throw ReadError("expected one document, found several", line);
        }

        ~YamlDocument() {
            yaml_document_delete(&mDocument);
        }

        YamlDocument(const YamlDocument &) = delete;

        YamlDocument &operator=(const YamlDocument &) = delete;

        // null for a file without a value
        const yaml_node_t *root() {
            return yaml_document_get_root_node(&mDocument);
        }

        const yaml_node_t &node(int id) {
            return *yaml_document_get_node(&mDocument, id);
        }

        static size_t lineOf(const yaml_node_t &node) {
            return node.start_mark.line + 1;
        }

        static std::string textOf(const yaml_node_t &node) {
            return {reinterpret_cast<const char *>(node.data.scalar.value), node.data.scalar.length};
        }

    private:
        static void _load(yaml_parser_t &parser, yaml_document_t &document) {
            if (yaml_parser_load(&parser, &document))
                return;
            const std::string problem = parser.problem == nullptr ? "this is not valid YAML" : parser.problem;
            const size_t line = parser.error == YAML_READER_ERROR ? parser.mark.line : parser.problem_mark.line;
            throw ReadError(problem, line + 1);
        }

        yaml_document_t mDocument;
    };

    std::string yamlScalar(const yaml_node_t &node) {
        const std::string text = YamlDocument::textOf(node);
        const std::string_view tag(reinterpret_cast<const char *>(node.tag));
        const bool typed = tag == YAML_INT_TAG || tag == YAML_FLOAT_TAG || tag == YAML_BOOL_TAG || tag == YAML_NULL_TAG;
        const bool plain = node.data.scalar.style == YAML_PLAIN_SCALAR_STYLE && tag == YAML_STR_TAG;
        const std::optional<std::string> value = typed || plain ? plainValue(text) : std::nullopt;
        return value ? *value : json::quote(text);
    }

    struct YamlEntry {
        std::string mName;
        size_t mLine;
        const yaml_node_t *mValue;
    };

    // the keys of a map, then those of the maps it merges with "<<", which never replace its own
    class YamlEntries {
    public:
        YamlEntries(YamlDocument &document, const yaml_node_t &map) : mDocument(document) {
            _add(map, false, 0);
        }

        std::vector<YamlEntry> mEntries;

    private:
        // depth: of the maps that merge one another, each in the next
        void _add(const yaml_node_t &map, bool merged, size_t depth) {
            // a map may merge itself, or the same one many times over
            if (!mSeen.insert(&map).second)
                return;
            std::vector<YamlEntry> merges;
            const auto &pairs = map.data.mapping.pairs;
            for (const yaml_node_pair_t *pair = pairs.start; pair < pairs.top; ++pair) {
                const yaml_node_t &key = mDocument.node(pair->key);
                const size_t line = YamlDocument::lineOf(key);
                if (key.type != YAML_SCALAR_NODE)
                    throw ReadError("expected a text as a key", line);
                YamlEntry entry{YamlDocument::textOf(key), line, &mDocument.node(pair->value)};
                if (entry.mName == "<<" && key.data.scalar.style == YAML_PLAIN_SCALAR_STYLE)
                    merges.push_back(std::move(entry));
                else if (mNames.insert(entry.mName).second)
                    mEntries.push_back(std::move(entry));
                else if (!merged)
                    throw ReadError("the key \"" + entry.mName + "\" is there twice", line);
            }
            for (const YamlEntry &merge: merges)
                _merge(merge, depth + 1);
        }

        void _merge(const YamlEntry &merge, size_t depth) {
            if (depth > MAX_DEPTH)
                throw ReadError("too many maps merged in each other", merge.mLine);
            if (merge.mValue->type == YAML_MAPPING_NODE) {
                _add(*merge.mValue, true, depth);
                return;
            }
            if (merge.mValue->type != YAML_SEQUENCE_NODE)
                throw ReadError("expected a map to merge", merge.mLine);
            const auto &items = merge.mValue->data.sequence.items;
            for (const int *id = items.start; id < items.top; ++id) {
                if (mDocument.node(*id).type != YAML_MAPPING_NODE)
                    throw ReadError("expected a map to merge", merge.mLine);
                _add(mDocument.node(*id), true, depth);
            }
        }

        YamlDocument &mDocument;
        std::unordered_set<const yaml_node_t *> mSeen;
        std::unordered_set<std::string> mNames;
    };

    // line is the one of the key: a list, a map or an empty value starts on the next one
    void readYamlNode(YamlDocument &document, const yaml_node_t &node, size_t line, JsonOutput &output) {
        if (node.type == YAML_SEQUENCE_NODE) {
            output.open('[', line);
            for (const int *id = node.data.sequence.items.start; id < node.data.sequence.items.top; ++id) {
                const yaml_node_t &item = document.node(*id);
                readYamlNode(document, item, YamlDocument::lineOf(item), output);
            }
            output.close(']');
            return;
        }
        if (node.type != YAML_MAPPING_NODE) {
            output.scalar(yamlScalar(node), line);
            return;
        }
        output.open('{', line);
        for (const YamlEntry &entry: YamlEntries(document, node).mEntries) {
            output.key(entry.mName);
            readYamlNode(document, *entry.mValue, entry.mLine, output);
        }
        output.close('}');
    }

    void readYaml(const std::string &text, JsonOutput &output) {
        YamlDocument document(text);
        const yaml_node_t *root = document.root();
        if (root == nullptr || (root->type == YAML_SCALAR_NODE && yamlScalar(*root) == "null")) {
            output.open('{', 1);
            output.close('}');
            return;
        }
        if (root->type != YAML_MAPPING_NODE)
            throw ReadError("expected keys with their values", YamlDocument::lineOf(*root));
        readYamlNode(document, *root, 1, output);
    }

    class YamlOutput {
    public:
        YamlOutput() {
            if (!yaml_emitter_initialize(&mEmitter))
                throw std::bad_alloc();
            mOwner.reset(&mEmitter);
            yaml_emitter_set_output(&mEmitter, &_append, &mText);
            yaml_emitter_set_unicode(&mEmitter, 1);
            // no line is cut
            yaml_emitter_set_width(&mEmitter, -1);
            yaml_event_t event;
            _emit(yaml_stream_start_event_initialize(&event, YAML_UTF8_ENCODING), event);
            _emit(yaml_document_start_event_initialize(&event, nullptr, nullptr, nullptr, 1), event);
        }

        YamlOutput(const YamlOutput &) = delete;

        YamlOutput &operator=(const YamlOutput &) = delete;

        void openList() {
            yaml_event_t event;
            _emit(yaml_sequence_start_event_initialize(&event, nullptr, nullptr, 1, YAML_BLOCK_SEQUENCE_STYLE), event);
        }

        void closeList() {
            yaml_event_t event;
            _emit(yaml_sequence_end_event_initialize(&event), event);
        }

        void openMap() {
            yaml_event_t event;
            _emit(yaml_mapping_start_event_initialize(&event, nullptr, nullptr, 1, YAML_BLOCK_MAPPING_STYLE), event);
        }

        void closeMap() {
            yaml_event_t event;
            _emit(yaml_mapping_end_event_initialize(&event), event);
        }

        void text(const std::string &value) {
            // the library knows what its own syntax needs, not that other readers take these for something else
            static const std::unordered_set<std::string> special{"yes", "no", "on", "off", "y", "n", "<<", "="};
            std::string lower = value;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char character) { return (char) std::tolower(character); });
            const bool quoted = plainValue(value) || special.count(lower) != 0
                                || value.find_first_of("\n\r") != std::string::npos;
            _scalar(value, quoted ? YAML_DOUBLE_QUOTED_SCALAR_STYLE : YAML_ANY_SCALAR_STYLE);
        }

        void plain(const std::string &value) {
            _scalar(value, YAML_PLAIN_SCALAR_STYLE);
        }

        std::string finish() {
            yaml_event_t event;
            _emit(yaml_document_end_event_initialize(&event, 1), event);
            _emit(yaml_stream_end_event_initialize(&event), event);
            return mText;
        }

    private:
        static int _append(void *text, unsigned char *buffer, size_t size) {
            static_cast<std::string *>(text)->append(reinterpret_cast<const char *>(buffer), size);
            return 1;
        }

        void _scalar(const std::string &value, yaml_scalar_style_t style) {
            yaml_event_t event;
            _emit(yaml_scalar_event_initialize(&event, nullptr, nullptr,
                                               reinterpret_cast<const unsigned char *>(value.data()),
                                               (int) value.size(), 1, 1, style),
                  event);
        }

        void _emit(int ready, yaml_event_t &event) {
            // the library refuses a text that is not utf-8
            if (!ready)
                throw WriteError("YAML cannot hold this text", "");
            if (!yaml_emitter_emit(&mEmitter, &event))
                throw WriteError(mEmitter.problem == nullptr ? "the YAML cannot be written" : mEmitter.problem, "");
        }

        yaml_emitter_t mEmitter;
        // not a destructor: the constructor writes too, and may throw
        std::unique_ptr<yaml_emitter_t, decltype(&yaml_emitter_delete)> mOwner{nullptr, &yaml_emitter_delete};
        std::string mText;
    };

    void readJsonValue(const json::Value &value, const std::vector<size_t> &lineStarts, JsonOutput &output) {
        const auto after = std::upper_bound(lineStarts.begin(), lineStarts.end(), value.mPosition);
        const size_t line = (size_t) (after - lineStarts.begin());
        switch (value.mType) {
            case json::Value::Type::Boolean:
                output.scalar(value.mBoolean ? "true" : "false", line);
                return;
            case json::Value::Type::Number:
                if (value.mInteger)
                    output.scalar(std::to_string(value.mWhole), line);
                else
                    output.number(value.mNumber, line);
                return;
            case json::Value::Type::String:
                output.string(value.mString, line);
                return;
            case json::Value::Type::Array:
                output.open('[', line);
                for (const auto &item: value.mArray)
                    readJsonValue(*item, lineStarts, output);
                output.close(']');
                return;
            case json::Value::Type::Object:
                output.open('{', line);
                for (const std::string &key: value.mKeys) {
                    output.key(key);
                    readJsonValue(*value.get(key), lineStarts, output);
                }
                output.close('}');
                return;
            default:
                output.scalar("null", line);
        }
    }

    void readJson(const std::string &text, JsonOutput &output) {
        json::Parser parser(text);
        const std::unique_ptr<json::Value> root = parser.parse();
        if (root == nullptr) {
            const size_t end = std::min(parser.position(), text.size());
            const size_t line = (size_t) std::count(text.begin(), text.begin() + (std::ptrdiff_t) end, '\n') + 1;
            throw ReadError("this is not valid JSON", line);
        }
        if (!root->isObject())
            throw ReadError("expected keys with their values", 1);
        std::vector<size_t> lineStarts{0};
        for (size_t position = text.find('\n'); position != std::string::npos; position = text.find('\n', position + 1))
            lineStarts.push_back(position + 1);
        readJsonValue(*root, lineStarts, output);
    }

    void readTomlNode(const toml::node &node, JsonOutput &output) {
        const size_t line = node.source().begin.line;
        if (const toml::table *table = node.as_table()) {
            // the library sorts the keys by name: back to the order of the file
            std::vector<std::pair<const toml::key *, const toml::node *>> entries;
            for (const auto &[key, value]: *table)
                entries.emplace_back(&key, &value);
            std::stable_sort(entries.begin(), entries.end(), [](const auto &left, const auto &right) {
                const toml::source_position &a = left.first->source().begin;
                const toml::source_position &b = right.first->source().begin;
                return a.line != b.line ? a.line < b.line : a.column < b.column;
            });
            output.open('{', std::max<size_t>(line, 1));
            for (const auto &[key, value]: entries) {
                output.key(std::string(key->str()));
                readTomlNode(*value, output);
            }
            output.close('}');
        } else if (const toml::array *array = node.as_array()) {
            output.open('[', line);
            for (const toml::node &item: *array)
                readTomlNode(item, output);
            output.close(']');
        } else if (const auto *text = node.as_string()) {
            output.string(text->get(), line);
        } else if (const auto *whole = node.as_integer()) {
            output.scalar(std::to_string(whole->get()), line);
        } else if (const auto *number = node.as_floating_point()) {
            output.number(number->get(), line);
        } else if (const auto *boolean = node.as_boolean()) {
            output.scalar(boolean->get() ? "true" : "false", line);
        } else {
            // dates and times: json has none
            std::ostringstream text;
            node.visit([&](const auto &value) {
                if constexpr (toml::is_date<decltype(value)> || toml::is_time<decltype(value)>
                              || toml::is_date_time<decltype(value)>)
                    text << value.get();
            });
            output.string(text.str(), line);
        }
    }

    void readToml(const std::string &text, JsonOutput &output) {
        try {
            readTomlNode(toml::parse(text), output);
        } catch (const toml::parse_error &error) {
            throw ReadError(std::string(error.description()), error.source().begin.line);
        }
    }

    std::string trimmed(const std::string &text) {
        const size_t first = text.find_first_not_of(" \t\r");
        return first == std::string::npos ? std::string()
                                          : text.substr(first, text.find_last_not_of(" \t\r") - first + 1);
    }

    bool isQuoted(const std::string &text) {
        return text.size() >= 2 && text.front() == '"' && text.back() == '"';
    }

    void readIni(const std::string &text, JsonOutput &output) {
        std::istringstream stream(text);
        std::string raw;
        std::unordered_set<std::string> names;
        std::unordered_set<std::string> keys;
        bool inSection = false;
        size_t line = 0;
        output.open('{', 1);
        while (std::getline(stream, raw)) {
            ++line;
            const std::string content = trimmed(raw);
            if (content.empty() || content[0] == ';' || content[0] == '#')
                continue;
            if (content[0] == '[') {
                const std::string name = content.back() == ']' ? trimmed(content.substr(1, content.size() - 2)) : "";
                if (name.empty())
                    throw ReadError("expected [name]", line);
                if (!names.insert(name).second)
                    throw ReadError("the section \"" + name + "\" is there twice", line);
                if (inSection)
                    output.close('}');
                output.key(name);
                output.open('{', line);
                inSection = true;
                keys.clear();
                continue;
            }
            const size_t separator = content.find('=');
            const std::string key = trimmed(content.substr(0, separator));
            if (separator == std::string::npos || key.empty())
                throw ReadError("expected key=value", line);
            if (!(inSection ? keys : names).insert(key).second)
                throw ReadError("the key \"" + key + "\" is there twice", line);
            const std::string value = trimmed(content.substr(separator + 1));
            output.key(key);
            const std::optional<std::string> plain = value.empty() ? std::nullopt : plainValue(value);
            if (plain && *plain != "null")
                output.scalar(*plain, line);
            else
                output.string(isQuoted(value) ? value.substr(1, value.size() - 2) : value, line);
        }
        if (inSection)
            output.close('}');
        output.close('}');
    }

    void readJsonTree(const json::Value &value, JsonOutput &output) {
        if (!value.isObject()) {
            output.string(value.mString, value.mPosition);
            return;
        }
        output.open('{', value.mPosition);
        for (const std::string &key: value.mKeys) {
            output.key(key);
            readJsonTree(*value.get(key), output);
        }
        output.close('}');
    }

    // the config.yml of the plugins' Config class: a text after the first colon of each line, the last one of a key
    // wins. "a.b" goes in a map "a", as in the other formats, unless "a" has a value too
    void readOld(const std::string &text, JsonOutput &output) {
        std::vector<std::string> order;
        std::unordered_map<std::string, std::pair<std::string, size_t>> values;
        std::istringstream stream(text);
        std::string raw;
        for (size_t line = 1; std::getline(stream, raw); ++line) {
            const std::string content = trimmed(raw);
            const size_t separator = content.find(':');
            if (content.empty() || content[0] == '#' || separator == std::string::npos)
                continue;
            const std::string key = trimmed(content.substr(0, separator));
            if (key.empty())
                continue;
            const std::string value = trimmed(content.substr(separator + 1));
            if (values.count(key) == 0)
                order.push_back(key);
            values[key] = {isQuoted(value) ? value.substr(1, value.size() - 2) : value, line};
        }

        json::Value root;
        root.mType = json::Value::Type::Object;
        root.mPosition = 1;
        for (const std::string &key: order) {
            bool nests = key.front() != '.' && key.back() != '.' && key.find("..") == std::string::npos
                         && (size_t) std::count(key.begin(), key.end(), '.') < MAX_DEPTH / 2;
            for (size_t dot = key.find('.'); nests && dot != std::string::npos; dot = key.find('.', dot + 1))
                nests = values.count(key.substr(0, dot)) == 0;

            auto &[value, line] = values[key];
            json::Value *map = &root;
            size_t start = 0;
            for (size_t dot = key.find('.'); nests && dot != std::string::npos; dot = key.find('.', start)) {
                const std::string part = key.substr(start, dot - start);
                if (map->get(part) == nullptr) {
                    map->set(part, json::Value::ofObject());
                    map->mObject[part]->mPosition = line;
                }
                map = map->mObject[part].get();
                start = dot + 1;
            }
            auto leaf = json::Value::ofString(std::move(value));
            leaf->mPosition = line;
            map->set(key.substr(start), std::move(leaf));
        }
        readJsonTree(root, output);
    }

    class TextWriter {
    public:
        explicit TextWriter(const json::Value *comments) {
            if (comments == nullptr)
                return;
            for (const auto &comment: comments->mArray)
                mComments.push_back(comment->string());
        }

        std::string write(FalconConfigFormat format, const json::Value &root) {
            if (format == FALCON_CONFIG_YAML)
                return _yaml(root);
            if (format == FALCON_CONFIG_JSON) {
                _json(root, 0);
                return mText + "\n";
            }
            // the whole file comes first
            _comment("", "#");
            if (format == FALCON_CONFIG_TOML)
                _tomlTable(root, "", "");
            else if (format == FALCON_CONFIG_INI)
                _iniKeys(root, "");
            else
                _oldLines(root, "");
            return mText;
        }

    private:
        using Type = json::Value::Type;

        std::string _takeComment() {
            return mNextComment < mComments.size() ? mComments[mNextComment++] : std::string();
        }

        void _comment(const std::string &indent, const char *sign) {
            std::istringstream lines(_takeComment());
            std::string line;
            while (std::getline(lines, line))
                mText += indent + sign + (line.empty() ? "" : " ") + trimmed(line) + "\n";
        }

        // the comments of the values a list or map holds on one line: nowhere to write them
        void _skipComments(const json::Value &value) {
            for (const auto &item: value.mArray) {
                _takeComment();
                _skipComments(*item);
            }
            for (const std::string &key: value.mKeys) {
                _takeComment();
                _skipComments(*value.get(key));
            }
        }

        static bool _isEmpty(const json::Value &value) {
            return value.mArray.empty() && value.mKeys.empty();
        }

        static bool _isNested(const json::Value &value) {
            return (value.isArray() || value.isObject()) && !_isEmpty(value);
        }

        static std::string _number(const json::Value &value) {
            return value.mInteger ? std::to_string(value.mWhole) : numberText(value.mNumber);
        }

        // what the four formats write the same way
        static std::string _simple(const json::Value &value) {
            switch (value.mType) {
                case Type::Null:
                    return "null";
                case Type::Boolean:
                    return value.mBoolean ? "true" : "false";
                case Type::Number:
                    return _number(value);
                case Type::Array:
                    return "[]";
                case Type::Object:
                    return "{}";
                default:
                    return json::quote(value.mString);
            }
        }

        static void _yamlValue(const json::Value &value, YamlOutput &output) {
            switch (value.mType) {
                case Type::String:
                    output.text(value.mString);
                    return;
                case Type::Array:
                    output.openList();
                    for (const auto &item: value.mArray)
                        _yamlValue(*item, output);
                    output.closeList();
                    return;
                case Type::Object:
                    output.openMap();
                    for (const std::string &key: value.mKeys) {
                        output.text(key);
                        _yamlValue(*value.get(key), output);
                    }
                    output.closeMap();
                    return;
                default:
                    output.plain(_simple(value));
            }
        }

        // the line of each value, in the order of the comments
        static void _yamlLines(YamlDocument &document, const yaml_node_t &node, size_t line,
                               std::vector<size_t> &lines) {
            lines.push_back(line);
            if (node.type == YAML_SEQUENCE_NODE) {
                for (const int *id = node.data.sequence.items.start; id < node.data.sequence.items.top; ++id) {
                    const yaml_node_t &item = document.node(*id);
                    _yamlLines(document, item, YamlDocument::lineOf(item), lines);
                }
            } else if (node.type == YAML_MAPPING_NODE) {
                const auto &pairs = node.data.mapping.pairs;
                for (const yaml_node_pair_t *pair = pairs.start; pair < pairs.top; ++pair)
                    _yamlLines(document, document.node(pair->value),
                               YamlDocument::lineOf(document.node(pair->key)), lines);
            }
        }

        // the library writes no comment: it writes the values, then says where they are
        std::string _yaml(const json::Value &root) {
            YamlOutput output;
            _yamlValue(root, output);
            const std::string values = output.finish();
            std::vector<size_t> lines;
            if (!mComments.empty()) {
                YamlDocument document(values);
                _yamlLines(document, *document.root(), 1, lines);
                // a plugin may give fewer comments than values
                lines.resize(std::min(lines.size(), mComments.size()));
            }

            std::istringstream stream(values);
            std::string text;
            for (size_t line = 1; std::getline(stream, text); ++line) {
                const std::string indent(std::min(text.find_first_not_of(' '), text.size()), ' ');
                while (mNextComment < lines.size() && lines[mNextComment] <= line)
                    _comment(indent, "#");
                mText += text + "\n";
            }
            return mText;
        }

        void _json(const json::Value &value, size_t depth) {
            if (!_isNested(value)) {
                mText += _simple(value);
                return;
            }
            const std::string indent((depth + 1) * 2, ' ');
            const bool object = value.isObject();
            mText += object ? "{" : "[";
            const size_t count = object ? value.mKeys.size() : value.mArray.size();
            for (size_t index = 0; index < count; ++index) {
                mText += (index == 0 ? "\n" : ",\n") + indent;
                if (object)
                    mText += json::quote(value.mKeys[index]) + ": ";
                _json(object ? *value.get(value.mKeys[index]) : *value.mArray[index], depth + 1);
            }
            mText += "\n" + std::string(depth * 2, ' ') + (object ? "}" : "]");
        }

        static std::string _tomlKey(const std::string &key) {
            const bool bare = !key.empty() && std::all_of(key.begin(), key.end(), [](unsigned char character) {
                return (character < 0x80 && std::isalnum(character)) || character == '_' || character == '-';
            });
            return bare ? key : _tomlText(key);
        }

        static std::string _tomlText(const std::string &text) {
            std::string result;
            // the only control character json leaves as it is
            for (const char character: json::quote(text))
                result += character == 0x7F ? std::string("\\u007f") : std::string(1, character);
            return result;
        }

        static std::string _join(const std::string &path, const std::string &key) {
            return path.empty() ? key : path + "." + key;
        }

        static std::string _tomlInline(const json::Value &value, const std::string &path) {
            if (value.mType == Type::Null)
                throw WriteError("TOML has no empty value", path);
            if (value.isString())
                return _tomlText(value.mString);
            if (!_isNested(value))
                return _simple(value);
            std::string text;
            for (size_t index = 0; index < value.mArray.size(); ++index)
                text += (index == 0 ? "" : ", ")
                        + _tomlInline(*value.mArray[index], path + "[" + std::to_string(index) + "]");
            for (const std::string &key: value.mKeys)
                text += (text.empty() ? "" : ", ") + _tomlKey(key) + " = "
                        + _tomlInline(*value.get(key), _join(path, key));
            return value.isObject() ? "{ " + text + " }" : "[" + text + "]";
        }

        static bool _isTableList(const json::Value &value) {
            return value.isArray() && !value.mArray.empty()
                   && std::all_of(value.mArray.begin(), value.mArray.end(),
                                  [](const auto &item) { return item->isObject(); });
        }

        static bool _isTable(const json::Value &value) {
            return value.isObject() || _isTableList(value);
        }

        static size_t _countValues(const json::Value &value) {
            size_t count = 1;
            for (const auto &item: value.mArray)
                count += _countValues(*item);
            for (const std::string &key: value.mKeys)
                count += _countValues(*value.get(key));
            return count;
        }

        // the keys of a table end at the next [header]: its own values first, then its tables
        void _tomlTable(const json::Value &table, const std::string &header, const std::string &path) {
            const size_t start = mNextComment;
            for (const std::string &key: table.mKeys) {
                const json::Value &value = *table.get(key);
                if (_isTable(value)) {
                    mNextComment += _countValues(value);
                    continue;
                }
                _comment("", "#");
                mText += _tomlKey(key) + " = " + _tomlInline(value, _join(path, key)) + "\n";
                _skipComments(value);
            }
            const size_t end = mNextComment;
            mNextComment = start;
            for (const std::string &key: table.mKeys) {
                const json::Value &value = *table.get(key);
                if (!_isTable(value)) {
                    mNextComment += _countValues(value);
                    continue;
                }
                const std::string name = header + (header.empty() ? "" : ".") + _tomlKey(key);
                if (!mText.empty())
                    mText += "\n";
                _comment("", "#");
                if (value.isObject()) {
                    mText += "[" + name + "]\n";
                    _tomlTable(value, name, _join(path, key));
                    continue;
                }
                for (size_t index = 0; index < value.mArray.size(); ++index) {
                    if (index > 0)
                        mText += "\n";
                    _comment("", "#");
                    mText += "[[" + name + "]]\n";
                    _tomlTable(*value.mArray[index], name, _join(path, key) + "[" + std::to_string(index) + "]");
                }
            }
            mNextComment = end;
        }

        static void _checkIniName(const std::string &name, const std::string &path) {
            if (name.empty() || trimmed(name) != name || name.find_first_of("=\n\r") != std::string::npos
                || std::string_view("[;#").find(name[0]) != std::string_view::npos)
                throw WriteError("INI cannot hold this name", path);
        }

        void _iniKeys(const json::Value &keys, const std::string &section) {
            const size_t start = mNextComment;
            for (const std::string &key: keys.mKeys) {
                const json::Value &value = *keys.get(key);
                const std::string path = _join(section, key);
                _checkIniName(key, path);
                if (value.isObject() && section.empty()) {
                    mNextComment += _countValues(value);
                    continue;
                }
                if (value.isObject() || value.isArray() || value.mType == Type::Null)
                    throw WriteError("INI only holds texts, numbers, true and false, in one level of sections", path);
                _comment("", "#");
                mText += key + "=" + (value.isString() ? _iniText(value.mString, path) : _simple(value)) + "\n";
            }
            if (!section.empty())
                return;
            mNextComment = start;
            for (const std::string &key: keys.mKeys) {
                const json::Value &value = *keys.get(key);
                if (!value.isObject()) {
                    _takeComment();
                    continue;
                }
                if (!mText.empty())
                    mText += "\n";
                _comment("", "#");
                mText += "[" + key + "]\n";
                _iniKeys(value, key);
            }
        }

        static std::string _iniText(const std::string &text, const std::string &path) {
            if (text.find_first_of("\n\r") != std::string::npos)
                throw WriteError("INI cannot hold a text of several lines", path);
            const bool plain = !text.empty() && !plainValue(text) && trimmed(text) == text && !isQuoted(text);
            return plain || text.empty() ? text : "\"" + text + "\"";
        }

        void _oldLines(const json::Value &map, const std::string &prefix) {
            for (const std::string &key: map.mKeys) {
                const json::Value &value = *map.get(key);
                const std::string path = _join(prefix, key);
                if (path.empty() || trimmed(path) != path || path[0] == '#'
                    || path.find_first_of(":\n\r") != std::string::npos)
                    throw WriteError("the old format cannot hold this name", path);
                if (value.isArray() || value.mType == Type::Null)
                    throw WriteError("the old format only holds texts, numbers, true and false", path);
                _comment("", "#");
                if (value.isObject())
                    _oldLines(value, path);
                else
                    mText += path + ": " + (value.isString() ? _oldText(value.mString, path) : _simple(value)) + "\n";
            }
        }

        static std::string _oldText(const std::string &text, const std::string &path) {
            if (text.find_first_of("\n\r") != std::string::npos)
                throw WriteError("the old format cannot hold a text of several lines", path);
            const bool plain = !text.empty() && trimmed(text) == text && text.find_first_of(":#\"") == std::string::npos;
            return plain ? text : "\"" + text + "\"";
        }

        std::vector<std::string> mComments;
        size_t mNextComment = 0;
        std::string mText;
    };
}

std::string PluginConfigText::read(FalconConfigFormat format, const std::string &text) {
    try {
        JsonOutput output;
        // editors of Windows put a byte order mark first
        const std::string content = text.rfind("\xEF\xBB\xBF", 0) == 0 ? text.substr(3) : text;
        switch (format) {
            case FALCON_CONFIG_YAML:
                readYaml(content, output);
                break;
            case FALCON_CONFIG_JSON:
                readJson(content, output);
                break;
            case FALCON_CONFIG_TOML:
                readToml(content, output);
                break;
            case FALCON_CONFIG_INI:
                readIni(content, output);
                break;
            case FALCON_CONFIG_OLD:
                readOld(content, output);
                break;
            default:
                throw ReadError("unknown format", 0);
        }
        return output.finish();
    } catch (const ReadError &error) {
        return "{\"error\":" + json::quote(error.what()) + ",\"line\":" + std::to_string(error.mLine) + "}";
    } catch (const std::exception &error) {
        return "{\"error\":" + json::quote(error.what()) + ",\"line\":0}";
    }
}

std::string PluginConfigText::write(FalconConfigFormat format, const std::string &json) {
    try {
        const std::unique_ptr<json::Value> request = json::parse(json);
        const json::Value *value = request == nullptr ? nullptr : request->get("value");
        if (format > FALCON_CONFIG_OLD || value == nullptr || !value->isObject())
            throw WriteError("expected {\"value\":{...}} and a known format", "");
        return "{\"text\":" + json::quote(TextWriter(request->get("comments")).write(format, *value)) + "}";
    } catch (const WriteError &error) {
        return "{\"error\":" + json::quote(error.what()) + ",\"path\":" + json::quote(error.mPath) + "}";
    } catch (const std::exception &error) {
        return "{\"error\":" + json::quote(error.what()) + ",\"path\":\"\"}";
    }
}
