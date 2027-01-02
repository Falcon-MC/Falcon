#pragma once

#include "PluginApiTestSupport.h"

#include "Falcon/Plugin/WasmPlugin.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace PluginApiTests {
    // a value of falcon.wit; a present option is its content, a list<u8> a text
    class WitValue {
    public:
        enum class Kind { None, Integer, Real, Text, List };

        WitValue() = default;

        template <typename T>
        requires std::is_integral_v<T> WitValue(T value) : mKind(Kind::Integer), mInteger((int64_t) value) {}

        WitValue(double value) : mKind(Kind::Real), mReal(value) {}

        WitValue(const char *value) : mKind(Kind::Text), mText(value) {}

        WitValue(std::string value) : mKind(Kind::Text), mText(std::move(value)) {}

        WitValue(const std::vector<uint8_t> &value) : mKind(Kind::Text), mText(value.begin(), value.end()) {}

        // the fields of a record, or the elements of a list
        template <typename... Parts>
        static WitValue of(Parts &&...parts) {
            WitValue value;
            value.mKind = Kind::List;
            (value.mList.emplace_back(std::forward<Parts>(parts)), ...);
            return value;
        }

        bool present() const {
            return mKind != Kind::None;
        }

        // no value, zero, an empty text, or nothing but those
        bool isBlank() const;

        int64_t integer() const;

        double real() const;

        const std::string &text() const;

        const std::vector<WitValue> &list() const;

        void add(WitValue value) {
            mKind = Kind::List;
            mList.push_back(std::move(value));
        }

        const WitValue &operator[](size_t index) const {
            return list().at(index);
        }

        // numbers as a float keeps them
        bool operator==(const WitValue &other) const;

        std::string describe() const;

    private:
        Kind mKind = Kind::None;
        int64_t mInteger = 0;
        double mReal = 0;
        std::string mText;
        std::vector<WitValue> mList;
    };

    // a WebAssembly plugin that does what the test says: it imports every function there is, and hands each call of the
    // server back to the test. Arguments and results cross as falcon.wit says, whatever WasmImports does
    class WasmGuest {
    public:
        struct Callback {
            WasmPlugin::Export mExport;
            uint64_t mArguments[8];
        };

        // what the export returns, 0 for none
        using Handler = std::function<uint64_t(const Callback &callback)>;

        explicit WasmGuest(Server &server);

        ~WasmGuest();

        WasmGuest(const WasmGuest &) = delete;

        WasmGuest &operator=(const WasmGuest &) = delete;

        template <typename... Arguments>
        WitValue operator()(const std::string &function, Arguments &&...arguments) {
            std::vector<WitValue> values;
            (values.emplace_back(std::forward<Arguments>(arguments)), ...);
            return _call(function, values);
        }

        template <typename... Arguments>
        void is(const WitValue &expected, const std::string &function, Arguments &&...arguments) {
            const WitValue value = (*this)(function, std::forward<Arguments>(arguments)...);
            if (!(value == expected))
                throw std::runtime_error(function + " returned " + value.describe() + " instead of "
                                         + expected.describe());
        }

        void handle(Handler handler) {
            mHandler = std::move(handler);
        }

        // for a handler that returns a text or reads one
        uint64_t returnText(const std::string &text);

        std::string readText(uint64_t address, uint64_t length);

        // a variant is its case, then its value
        uint64_t returnServiceValue(const WitValue &value);

        WitValue readServiceValues(uint64_t address, uint64_t count);

        // a guest of its own calls one function with the same word for every argument, wherever that leads
        static void callWith(size_t import, uint64_t word);

        WasmPlugin &plugin() {
            return *mPlugin;
        }

        // the functions called with arguments of the test, in this process
        static std::set<std::string> &called();

        // every signature of WasmImports is the one the file gives the function
        static void checkSignatures();

    private:
        WitValue _call(const std::string &function, const std::vector<WitValue> &arguments);

        bool _run(size_t index, const std::vector<uint64_t> &words);

        uint32_t _allocate(uint32_t size, uint32_t alignment);

        void _write(uint32_t address, const void *data, size_t size);

        void _read(uint32_t address, void *data, size_t size);

        struct Codec;

        Server &mServer;
        WasmPlugin *mPlugin = nullptr;
        Handler mHandler;
        std::string mProblem;
        int mDepth = 0;
    };
}
