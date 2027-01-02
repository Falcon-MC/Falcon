#include "Falcon/Plugin/PluginConfigText.h"
#include "Falcon/Plugin/PluginServerApi.h"

#include <falcon/Config.hpp>
#include <falcon/ConfigFile.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
    void same(const std::string &actual, const std::string &expected, const std::string &what) {
        if (actual != expected)
            throw std::runtime_error(what + ":\n" + actual + "\ninstead of\n" + expected);
    }

    void reads(FalconConfigFormat format, const std::string &text, const std::string &expected) {
        same(PluginConfigText::read(format, text), expected, "reading " + text);
    }

    void writes(FalconConfigFormat format, const std::string &json, const std::string &expected) {
        const falcon::ConfigNode answer = falcon::detail::ConfigJson(PluginConfigText::write(format, json).c_str()).read();
        same(answer.get("text", answer.get("path", "") + ": " + answer.get("error", "")), expected, "writing " + json);
    }

    void readsYaml() {
        reads(FALCON_CONFIG_YAML, "", R"({"value":{},"lines":[1]})");
        reads(FALCON_CONFIG_YAML, "# a comment\n", R"({"value":{},"lines":[1]})");
        reads(FALCON_CONFIG_YAML, "\xEF\xBB\xBF" "a: 1\r\nb: x\r\n", R"({"value":{"a":1,"b":"x"},"lines":[1,1,2]})");
        reads(FALCON_CONFIG_YAML, "name: First # comment\nobjective:\n  amount: 64\n  rate: 2.0\nlots:\n  - item: a\n  - b\n",
              R"({"value":{"name":"First","objective":{"amount":64,"rate":2.0},"lots":[{"item":"a"},"b"]},)"
              R"("lines":[1,1,2,3,4,5,6,6,7]})");
        reads(FALCON_CONFIG_YAML, "a: 2535412345678901\nb: 99999999999999999999\nc: 0x1F\nd: 1.20.1\ne: '12'\nf: .5\ng: -3",
              R"({"value":{"a":2535412345678901,"b":"99999999999999999999","c":31,"d":"1.20.1","e":"12","f":0.5,"g":-3},)"
              R"("lines":[1,1,2,3,4,5,6,7]})");
        reads(FALCON_CONFIG_YAML, "a: true\nb: no\nc: ~\nd: null\ne:\nf: .inf\ng: |\n  two\n  lines\n",
              R"({"value":{"a":true,"b":"no","c":null,"d":null,"e":null,"f":".inf","g":"two\nlines\n"},)"
              R"("lines":[1,1,2,3,4,5,6,7]})");
        reads(FALCON_CONFIG_YAML, "a: &x {n: 1}\nb: *x\n",
              R"({"value":{"a":{"n":1},"b":{"n":1}},"lines":[1,1,1,2,1]})");

        reads(FALCON_CONFIG_YAML, "base: &b {n: 1, m: 2}\nmine:\n  <<: *b\n  m: 3\nboth:\n  <<: [{n: 7}, *b]\n",
              R"({"value":{"base":{"n":1,"m":2},"mine":{"m":3,"n":1},"both":{"n":7,"m":2}},)"
              R"("lines":[1,1,1,1,2,4,1,5,6,1]})");
        reads(FALCON_CONFIG_YAML, "a: &a\n  <<: *a\n  k: 1\n'<<': text\n",
              R"({"value":{"a":{"k":1},"<<":"text"},"lines":[1,1,3,4]})");
        reads(FALCON_CONFIG_YAML, "a:\n  <<: 5\n", R"({"error":"expected a map to merge","line":2})");

        reads(FALCON_CONFIG_YAML, "a: 1\nb: 2\na: 3\n", R"({"error":"the key \"a\" is there twice","line":3})");
        reads(FALCON_CONFIG_YAML, "- a\n", R"({"error":"expected keys with their values","line":1})");
        reads(FALCON_CONFIG_YAML, "a: 1\n---\nb: 2\n", R"({"error":"expected one document, found several","line":3})");
        reads(FALCON_CONFIG_YAML, "[a, b]: 1\n", R"({"error":"expected a text as a key","line":1})");
        const std::string broken = PluginConfigText::read(FALCON_CONFIG_YAML, "a: 1\nb: [1, 2\nc: 3\n");
        if (broken.rfind("{\"error\":", 0) != 0 || broken.find("\"line\":0}") != std::string::npos)
            throw std::runtime_error("a broken file has no line: " + broken);

        // the library frees by hand: each of these leaves it at another step
        for (const std::string text: {"a: 1\n---\nb: [1\n", "a: 1\n...\n\"", "a: \xFF\n", "a: *none\n", "a: &x 1\nb: &x [*x\n",
                                      "%YAML 9.9\n---\na: 1\n", "a: 1\n b: 2\n", "\ta: 1\n", "a: !<x\n", "a: \"\\q\"\n"}) {
            const std::string refused = PluginConfigText::read(FALCON_CONFIG_YAML, text);
            if (refused.rfind("{\"error\":", 0) != 0)
                throw std::runtime_error("a broken file was read: " + text + refused);
        }
        for (const std::string json: {"{\"value\":{\"a\":\"\xFF\"}}", "{\"value\":{\"a\":[{\"\xFF\":1}]}}"})
            writes(FALCON_CONFIG_YAML, json, ": YAML cannot hold this text");

        std::string bomb = "a0: &a0 [" + std::string(1000, 'x') + "]\n";
        for (int level = 1; level < 12; ++level) {
            const std::string previous = "*a" + std::to_string(level - 1);
            bomb += "a" + std::to_string(level) + ": &a" + std::to_string(level) + " [" + previous;
            for (int copy = 1; copy < 10; ++copy)
                bomb += ", " + previous;
            bomb += "]\n";
        }
        if (PluginConfigText::read(FALCON_CONFIG_YAML, bomb).rfind("{\"error\":\"the file holds too much\"", 0) != 0)
            throw std::runtime_error("aliases grew without a limit");
        for (const auto format: {FALCON_CONFIG_YAML, FALCON_CONFIG_JSON, FALCON_CONFIG_TOML}) {
            const std::string deep = (format == FALCON_CONFIG_TOML ? "a = " : "{\"a\": ") + std::string(5000, '[')
                                     + std::string(5000, ']') + (format == FALCON_CONFIG_TOML ? "" : "}");
            if (PluginConfigText::read(format, deep).rfind("{\"error\":", 0) != 0)
                throw std::runtime_error("lists went in each other without a limit");
        }
        // each map merges the one before it
        std::string chain = "m0: &m0 {a: 1}\n";
        for (int index = 1; index < 20000; ++index)
            chain += "m" + std::to_string(index) + ": &m" + std::to_string(index) + " {<<: *m"
                     + std::to_string(index - 1) + "}\n";
        if (PluginConfigText::read(FALCON_CONFIG_YAML, chain).rfind("{\"error\":\"too many maps merged", 0) != 0)
            throw std::runtime_error("maps merged one another without a limit");
        // each name between the dots is a table in the one before it
        std::string dotted = "a";
        for (int index = 0; index < 100000; ++index)
            dotted += ".a";
        if (PluginConfigText::read(FALCON_CONFIG_TOML, dotted + " = 1").rfind("{\"error\":", 0) != 0
            || PluginConfigText::read(FALCON_CONFIG_TOML, "[" + dotted + "]").rfind("{\"error\":", 0) != 0)
            throw std::runtime_error("tables went in each other without a limit");
    }

    void readsTheOthers() {
        reads(FALCON_CONFIG_JSON, "{\n  \"b\": 9007199254740993,\n  \"a\": [1.0,\n \"\\ud83d\\ude00\", null]\n}",
              "{\"value\":{\"b\":9007199254740993,\"a\":[1.0,\"\xF0\x9F\x98\x80\",null]},\"lines\":[1,2,3,3,4,4]}");
        reads(FALCON_CONFIG_JSON, "{\n  \"a\": 1,\n  \"b\" 2\n}", R"({"error":"this is not valid JSON","line":3})");
        reads(FALCON_CONFIG_JSON, "[1]", R"({"error":"expected keys with their values","line":1})");

        reads(FALCON_CONFIG_TOML, "z = 1\na = \"x\"\nday = 2026-01-02\n[t.u]\nk = [1, 2.5]\n[[l]]\nn = 1\n[[l]]\nn = 2\n",
              R"({"value":{"z":1,"a":"x","day":"2026-01-02","t":{"u":{"k":[1,2.5]}},"l":[{"n":1},{"n":2}]},)"
              R"("lines":[1,1,2,3,4,4,5,5,5,6,6,7,8,9]})");
        reads(FALCON_CONFIG_TOML, "a = 1\nb = inf\n", R"({"error":"expected a finite number","line":2})");
        // toml++ 3.4 ended the program on these
        for (const std::string text: {"[", "[.]\nk = 1\n", "[..]\nk = 1\n", "[!]\nk = 1\n", "a = ", "= 1", "a.", "[[a]"}) {
            if (PluginConfigText::read(FALCON_CONFIG_TOML, text).rfind("{\"error\":", 0) != 0)
                throw std::runtime_error("a broken file was read: " + text);
        }
        const std::string twice = PluginConfigText::read(FALCON_CONFIG_TOML, "a = 1\na = 2\n");
        if (twice.find("\"line\":2}") == std::string::npos)
            throw std::runtime_error("a broken file has no line: " + twice);

        reads(FALCON_CONFIG_INI, "; comment\nname = Falcon ; 1\n\n[net]\nport=19132\non=true\nid=\"12\"\nempty=\n[b]\n",
              R"({"value":{"name":"Falcon ; 1","net":{"port":19132,"on":true,"id":"12","empty":""},"b":{}},)"
              R"("lines":[1,2,4,5,6,7,8,9]})");
        reads(FALCON_CONFIG_INI, "a=1\nb\n", R"({"error":"expected key=value","line":2})");
        reads(FALCON_CONFIG_INI, "[a]\nk=1\nk=2\n", R"({"error":"the key \"k\" is there twice","line":3})");
        reads(FALCON_CONFIG_INI, "[a]\n[a]\n", R"({"error":"the section \"a\" is there twice","line":2})");
        reads(FALCON_CONFIG_INI, "[a\n", R"({"error":"expected [name]","line":1})");
        reads(9, "", R"({"error":"unknown format","line":0})");
    }

    void writesEach() {
        const std::string quest = R"({"value":{"lots":[{"item":"a: b","count":2},{"item":"no","count":1}],"name":"First",)"
                                  R"("objective":{"type":"mine","rate":0.1}},)"
                                  R"("comments":["","the rewards","","what is given","","","","","shown","goal","the type"]})";
        writes(FALCON_CONFIG_YAML, quest,
               "# the rewards\nlots:\n# what is given\n- item: 'a: b'\n  count: 2\n- item: \"no\"\n"
               "  count: 1\n# shown\nname: First\n# goal\nobjective:\n  # the type\n  type: mine\n  rate: 0.1\n");
        writes(FALCON_CONFIG_TOML, quest,
               "# shown\nname = \"First\"\n\n# the rewards\n[[lots]]\n# what is given\nitem = \"a: b\"\ncount = 2\n\n"
               "[[lots]]\nitem = \"no\"\ncount = 1\n\n# goal\n[objective]\n# the type\ntype = \"mine\"\nrate = 0.1\n");
        writes(FALCON_CONFIG_JSON, R"({"value":{"a":[1,"x"],"b":{"c":null},"d":[],"e":{}}})",
               "{\n  \"a\": [\n    1,\n    \"x\"\n  ],\n  \"b\": {\n    \"c\": null\n  },\n  \"d\": [],\n  \"e\": {}\n}\n");
        writes(FALCON_CONFIG_INI, R"({"value":{"s":{"k":"v","n":"12"},"top":true},"comments":["","section","","","first"]})",
               "# first\ntop=true\n\n# section\n[s]\nk=v\nn=\"12\"\n");
        writes(FALCON_CONFIG_YAML, R"({"value":{}})", "{}\n");
        writes(FALCON_CONFIG_YAML, R"({"value":{"a":1,"b":2},"comments":["file","one"]})", "# file\n# one\na: 1\nb: 2\n");
        writes(FALCON_CONFIG_YAML, R"({"value":{"a":1},"comments":["","","","more"]})", "a: 1\n");
        writes(FALCON_CONFIG_TOML, R"({"value":{"a":1,"b":{"c":2}},"comments":["file"]})", "# file\na = 1\n\n[b]\nc = 2\n");
        writes(FALCON_CONFIG_INI, R"({"value":{"a":1,"b":{"c":2}},"comments":["file"]})", "# file\na=1\n\n[b]\nc=2\n");

        writes(FALCON_CONFIG_INI, R"({"value":{"a":{"list":[1]}}})",
               "a.list: INI only holds texts, numbers, true and false, in one level of sections");
        writes(FALCON_CONFIG_INI, R"({"value":{"a":"two\nlines"}})", "a: INI cannot hold a text of several lines");
        writes(FALCON_CONFIG_TOML, R"({"value":{"a":[1,null]}})", "a[1]: TOML has no empty value");
        writes(FALCON_CONFIG_YAML, "nothing", ": expected {\"value\":{...}} and a known format");
    }

    // what Plugin::config() reads and writes, and back
    void oldFormat(const fs::path &root) {
        reads(FALCON_CONFIG_OLD, "# a comment\nmessage: Hello: you\ncolor: #ff0000\n\nno colon\n: x\nquoted: \"say \"hi\"\"\n"
                                 "id: 007\nempty:\na.b: 1\na.c: [x\nid: 8\n",
              R"({"value":{"message":"Hello: you","color":"#ff0000","quoted":"say \"hi\"","id":"8","empty":"",)"
              R"("a":{"b":"1","c":"[x"}},"lines":[1,2,3,7,12,9,10,10,11]})");
        reads(FALCON_CONFIG_OLD, "a: 1\na.b: 2\n.c: 3\nd..e: 4\n",
              R"({"value":{"a":"1","a.b":"2",".c":"3","d..e":"4"},"lines":[1,1,2,3,4]})");
        if (PluginConfigText::read(FALCON_CONFIG_OLD, "a" + std::string(100000, '.') + "b: 1").rfind("{\"value\":", 0) != 0)
            throw std::runtime_error("a key of dots was refused");
        writes(FALCON_CONFIG_OLD,
               R"({"value":{"m":"a: b","n":1,"s":{"t":true,"e":""}},"comments":["","the text","","group","one"]})",
               "# the text\nm: \"a: b\"\nn: 1\n# group\n# one\ns.t: true\ns.e: \"\"\n");
        writes(FALCON_CONFIG_OLD, R"({"value":{"a":[1]}})", "a: the old format only holds texts, numbers, true and false");
        writes(FALCON_CONFIG_OLD, R"({"value":{"a:b":1}})", "a:b: the old format cannot hold this name");

        fs::create_directories(root);
        const std::string path = (root / "config.yml").string();
        const std::vector<std::string> texts{"", "a", " a ", "#a", "a: b", "say \"hi\"", "\"", "\"\"", "@a", "%d", "[a", "'a'", "1.20",
                                             "true", "- a", "*", "a\\b", "\xC2\xA7" "a", "http://a.b/c"};
        falcon::Config old(path);
        for (size_t index = 0; index < texts.size(); ++index)
            old.set("group.key" + std::to_string(index), texts[index]);
        old.set("number", 12);
        old.set("rate", 0.25);
        old.set("flag", true);
        old.save();
        falcon::detail::gApi = &PluginServerApi::get();
        falcon::ConfigFile<> now(path, "config.yml", falcon::ConfigFormat::Old);
        now.load();
        for (const int round: {1, 2}) {
            for (size_t index = 0; index < texts.size(); ++index)
                same(now->get<std::string>("group.key" + std::to_string(index)), texts[index], "a text of the old Config");
            if (now->get<int>("number") != 12 || now->get<double>("rate") != 0.25 || !now->get<bool>("flag"))
                throw std::runtime_error("a value of the old Config changed");
            // written by the new one, then read by both
            now->set("round", round);
            now.save();
            now.load();
            falcon::Config again(path);
            again.load();
            for (const std::string &key: old.keys())
                same(again.getString(key), old.getString(key), "the old Config after a save");
        }
    }

    // what is written is read back the same, whatever the texts hold
    void comesBack() {
        const std::vector<std::string> texts{"", " ", "a", " a", "a ", "true", "~", "null", "12", "1e3", "0x1F", "-", "- a",
                                             "?", "a: b", "a:", "a #b", "#a", "[a]", "{a}", "&a", "*a", "!a", "|", ">", "%a",
                                             "@a", "`a", "\"a\"", "'a'", "it's", "a\\b", "a\nb", "a\r\nb\n", "\ttab", "a\tb",
                                             "\x01", "\x7F", "---", "...", "=", "<<", "yes", "No", "2026-01-02", "1.20.1",
                                             "\xC3\xA9t\xC3\xA9 \xC2\xA7" "a", "a=b", "a;b", "a, b"};
        falcon::ConfigNode values = falcon::ConfigNode::map();
        falcon::ConfigNode list = falcon::ConfigNode::list();
        falcon::ConfigNode keys = falcon::ConfigNode::map();
        for (const std::string &text: texts) {
            list.add(text);
            falcon::detail::ConfigAccess::append(keys, text, text);
        }
        values.set("list", list);
        values.set("keys", keys);
        values.set("nested", std::vector<std::vector<int>>{{1, 2}, {}, {3}});
        values.set("maps", std::vector<std::map<std::string, falcon::ConfigNode>>{
                                   {{"inner", list}, {"z", 1}}, {}, {{"deep", std::map<std::string, int>{}.size()}}});
        values.set("numbers", std::vector<double>{0.1, 1e300, -2.5, 3, 1.0 / 3});
        values.set("large", INT64_MIN);

        std::string value;
        std::string comments;
        falcon::detail::ConfigJson::write(values, value, comments);
        for (const auto format: {FALCON_CONFIG_YAML, FALCON_CONFIG_JSON, FALCON_CONFIG_TOML}) {
            const std::string answer = PluginConfigText::write(format, "{\"value\":" + value + "}");
            const std::string text = falcon::detail::ConfigJson(answer.c_str()).read().get("text", answer.c_str());
            const std::string again = PluginConfigText::read(format, text);
            const falcon::ConfigNode result = falcon::detail::ConfigJson(again.c_str()).read();
            if (!result.has("value") || result.get<falcon::ConfigNode>("value") != values)
                throw std::runtime_error("format " + std::to_string(format) + " changed the values:\n" + text + again);
        }
    }

    struct Lot : falcon::ConfigStruct<Lot> {
        FALCON_CONFIG(item, "item", "what is given")
        std::string item;

        FALCON_CONFIG(count, "count", "", falcon::Default{1}, falcon::Range{1, 64})
        int count = 1;
    };

    struct Quest : falcon::ConfigStruct<Quest> {
        struct Objective : falcon::ConfigStruct<Objective> {
            FALCON_CONFIG(type, "type", "what to do", falcon::Choices{"mine", "kill"})
            std::string type;

            FALCON_CONFIG(amount, "amount", "", falcon::Default{1})
            int amount = 1;
        };

        FALCON_CONFIG(name, "name", "shown to the player")
        std::string name;

        FALCON_CONFIG(objective, "objective", "")
        Objective objective;

        FALCON_CONFIG(lots, "lots", "", falcon::Default{})
        std::vector<Lot> lots;
    };

    void throughThePluginApi(const fs::path &root) {
        falcon::detail::gApi = &PluginServerApi::get();
        for (const std::string name: {"quest.yml", "quest.json", "quest.toml"}) {
            const std::string path = (root / "quests" / name).string();
            falcon::ConfigFile<Quest> made(path, name);
            if (made.load())
                throw std::runtime_error("a file that is not there was read");
            made->name = "First";
            made->objective.type = "kill";
            made->lots.resize(2);
            made->lots[0].item = made->lots[1].item = "minecraft:stone";
            made->lots[1].count = 65;
            try {
                made.save();
                throw std::runtime_error("a value out of range was written");
            } catch (const falcon::ConfigError &) {
            }
            made->lots[1].count = 64;
            made.save();

            // off the main thread, as runAsync would
            std::string problem;
            std::thread([&] {
                try {
                    falcon::ConfigFile<Quest> read(path, name);
                    if (!read.load() || read->name != "First" || read->objective.type != "kill"
                        || read->objective.amount != 1 || read->lots.at(1).count != 64)
                        problem = "the struct did not come back";
                } catch (const std::exception &error) {
                    problem = error.what();
                }
            }).join();
            same(problem, "", name);
        }

        const std::string path = (root / "quests" / "wrong.yml").string();
        std::ofstream(path) << "name: First\nobjective:\n  type: kill\nlots:\n  - item: a\n    cuont: 2\n";
        try {
            falcon::ConfigFile<Quest>(path, "quests/wrong.yml").load();
            throw std::runtime_error("an unknown key was ignored");
        } catch (const falcon::ConfigError &error) {
            same(error.what(), "quests/wrong.yml:6: lots[0].cuont: unknown key", "the message");
        }
    }
}

int main() {
    const fs::path root = fs::temp_directory_path() / "falcon-plugin-config";
    std::error_code ignored;
    fs::remove_all(root, ignored);
    int result = 0;
    try {
        readsYaml();
        readsTheOthers();
        writesEach();
        comesBack();
        oldFormat(root);
        throughThePluginApi(root);
        std::cout << "plugin configuration checks passed\n";
    } catch (const std::exception &error) {
        std::cout << "plugin configuration regression: " << error.what() << '\n';
        result = 1;
    }
    fs::remove_all(root, ignored);
    return result;
}
