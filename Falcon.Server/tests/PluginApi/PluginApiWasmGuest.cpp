#include "PluginApiWasmGuest.h"

#include "Falcon/Plugin/WasmHost.h"
#include "Server/ServerPaths.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace PluginApiTests {
    namespace {
        // the guest's memory: the call to make, the callback to answer, then a heap
        constexpr uint32_t CALL_INDEX = 0;
        constexpr uint32_t HEAP_CELL = 8;
        constexpr uint32_t CALL_ARGUMENTS = 16;
        constexpr uint32_t CALL_RESULT = 512;
        constexpr uint32_t CALLBACK_EXPORT = 1024;
        constexpr uint32_t CALLBACK_ARGUMENTS = 1032;
        constexpr uint32_t CALLBACK_RESULT = 1200;
        constexpr uint32_t SERVICE_NAME = 1300;
        constexpr uint32_t SERVICE_RESULT = 1400;
        constexpr uint32_t HEAP = 65536;
        constexpr uint32_t CHUNK_RESULT = 1500;
        constexpr uint32_t CHUNK_BLOCKS = 2 * 1024 * 1024;
        const char *const SERVICE = "surface-wasm";
        const char *const PLUGIN = "falcon:plugin/plugin@1.2.0#";
        constexpr size_t MAX_FLAT_PARAMETERS = 16;

        struct WitType {
            enum class Kind {
                Bool, S32, U32, S64, U64, F32, F64, U8, U16, Text, List, Option, Record, Variant, Enum, Handle
            };

            Kind mKind = Kind::U32;
            // the element of a list or an option, the fields of a record, the cases of a variant: null without a value
            std::vector<std::shared_ptr<WitType>> mParts;

            uint32_t size() const {
                switch (mKind) {
                    case Kind::Bool:
                    case Kind::U8:
                    case Kind::Enum:
                        return 1;
                    case Kind::U16:
                        return 2;
                    case Kind::S32:
                    case Kind::U32:
                    case Kind::F32:
                    case Kind::Handle:
                        return 4;
                    case Kind::S64:
                    case Kind::U64:
                    case Kind::F64:
                    case Kind::Text:
                    case Kind::List:
                        return 8;
                    case Kind::Option:
                        return align(align(1, mParts[0]->alignment()) + mParts[0]->size(), alignment());
                    case Kind::Record: {
                        uint32_t size = 0;
                        for (const auto &part: mParts)
                            size = align(size, part->alignment()) + part->size();
                        return align(size, alignment());
                    }
                    case Kind::Variant: {
                        uint32_t size = 0;
                        for (const auto &part: mParts)
                            size = std::max(size, part == nullptr ? 0 : part->size());
                        return align(align(1, alignment()) + size, alignment());
                    }
                }
                return 0;
            }

            uint32_t alignment() const {
                if (mKind == Kind::Text || mKind == Kind::List)
                    return 4;
                if (mKind != Kind::Option && mKind != Kind::Record && mKind != Kind::Variant)
                    return size();
                uint32_t alignment = 1;
                for (const auto &part: mParts)
                    alignment = std::max(alignment, part == nullptr ? 1 : part->alignment());
                return alignment;
            }

            void flatten(std::string &out) const {
                switch (mKind) {
                    case Kind::S64:
                    case Kind::U64:
                        out += 'I';
                        return;
                    case Kind::F32:
                        out += 'f';
                        return;
                    case Kind::F64:
                        out += 'F';
                        return;
                    case Kind::Text:
                    case Kind::List:
                        out += "ii";
                        return;
                    case Kind::Option:
                        out += 'i';
                        mParts[0]->flatten(out);
                        return;
                    case Kind::Record:
                        for (const auto &part: mParts)
                            part->flatten(out);
                        return;
                    case Kind::Variant:
                        // only ever behind a pointer: what counts is that it takes more than one word
                        out += "iIi";
                        return;
                    default:
                        out += 'i';
                }
            }

            static uint32_t align(uint32_t value, uint32_t alignment) {
                return (value + alignment - 1) / alignment * alignment;
            }
        };

        struct WitFunction {
            WitType mParameters;
            std::shared_ptr<WitType> mResult;
            std::string mInterface;

            bool spillsParameters() const {
                std::string flat;
                mParameters.flatten(flat);
                return flat.size() > MAX_FLAT_PARAMETERS;
            }

            bool returnsPointer() const {
                std::string flat;
                if (mResult != nullptr)
                    mResult->flatten(flat);
                return flat.size() > 1;
            }

            std::string signature() const {
                std::string flat;
                if (spillsParameters())
                    flat = "i";
                else
                    mParameters.flatten(flat);
                if (returnsPointer())
                    return flat + "i:";
                flat += ':';
                if (mResult != nullptr)
                    mResult->flatten(flat);
                return flat;
            }
        };

        // as much of the language as falcon.wit uses
        class WitFile {
        public:
            static const WitFile &get() {
                static const WitFile file(std::string(FALCON_PLUGIN_API_HEADERS) + "/../../../wasm/falcon.wit");
                return file;
            }

            const std::map<std::string, WitFunction> &functions() const {
                return mFunctions;
            }

            const WitFunction &function(const std::string &name) const {
                const auto found = mFunctions.find(name);
                require(found != mFunctions.end(), "falcon.wit has no function " + name);
                return found->second;
            }

        private:
            explicit WitFile(const std::string &path) {
                _tokenize(path);
                const std::pair<const char *, WitType::Kind> primitives[] = {
                        {"bool", WitType::Kind::Bool},  {"s32", WitType::Kind::S32}, {"u32", WitType::Kind::U32},
                        {"s64", WitType::Kind::S64},    {"u64", WitType::Kind::U64}, {"f32", WitType::Kind::F32},
                        {"f64", WitType::Kind::F64},    {"u8", WitType::Kind::U8},   {"u16", WitType::Kind::U16},
                        {"string", WitType::Kind::Text}};
                for (const auto &[name, kind]: primitives)
                    *_named(name) = WitType{kind, {}};

                while (mNext < mTokens.size()) {
                    const std::string word = _take();
                    if (word == "package") {
                        _skipPast(";");
                    } else if (word == "world") {
                        _skipPast("}");
                    } else if (word == "interface") {
                        const std::string name = _take();
                        _expect("{");
                        while (mTokens[mNext] != "}")
                            _item(name);
                        _expect("}");
                    } else {
                        throw std::runtime_error("falcon.wit: unexpected " + word);
                    }
                }
            }

            void _tokenize(const std::string &path) {
                std::ifstream file(path);
                require(file.good(), "no " + path);
                std::string line;
                while (std::getline(file, line)) {
                    const size_t comment = line.find("//");
                    if (comment != std::string::npos)
                        line.erase(comment);
                    for (size_t at = 0; at < line.size();) {
                        if (std::isspace((unsigned char) line[at])) {
                            ++at;
                        } else if (line.compare(at, 2, "->") == 0) {
                            mTokens.emplace_back("->");
                            at += 2;
                        } else if (std::string("{}()<>:;,=").find(line[at]) != std::string::npos) {
                            mTokens.emplace_back(1, line[at++]);
                        } else {
                            const size_t end = std::min(line.size(), line.find_first_of("{}()<>:;,= \t", at));
                            mTokens.push_back(line.substr(at, end - at));
                            at = end;
                        }
                    }
                }
            }

            std::string _take() {
                require(mNext < mTokens.size(), "falcon.wit ends too early");
                return mTokens[mNext++];
            }

            bool _accept(const std::string &token) {
                if (mNext >= mTokens.size() || mTokens[mNext] != token)
                    return false;
                ++mNext;
                return true;
            }

            void _expect(const std::string &token) {
                const std::string word = _take();
                require(word == token, "falcon.wit: " + word + " instead of " + token);
            }

            void _skipPast(const std::string &token) {
                while (_take() != token) {
                }
            }

            void _item(const std::string &interface) {
                const std::string word = _take();
                if (word == "use") {
                    _skipPast(";");
                } else if (word == "resource") {
                    *_named(_take()) = WitType{WitType::Kind::Handle, {}};
                    _expect(";");
                } else if (word == "type") {
                    const std::string name = _take();
                    _expect("=");
                    *_named(name) = *_type();
                    _expect(";");
                } else if (word == "enum") {
                    *_named(_take()) = WitType{WitType::Kind::Enum, {}};
                    _skipPast("}");
                } else if (word == "variant") {
                    const std::string name = _take();
                    WitType variant{WitType::Kind::Variant, {}};
                    _expect("{");
                    while (!_accept("}")) {
                        _take();
                        variant.mParts.push_back(_accept("(") ? _type() : nullptr);
                        if (variant.mParts.back() != nullptr)
                            _expect(")");
                        _accept(",");
                    }
                    *_named(name) = variant;
                } else if (word == "record") {
                    const std::string name = _take();
                    _expect("{");
                    *_named(name) = _fields("}");
                } else {
                    _expect(":");
                    _expect("func");
                    _expect("(");
                    WitFunction function;
                    function.mInterface = interface;
                    function.mParameters = _fields(")");
                    if (_accept("->"))
                        function.mResult = _type();
                    _expect(";");
                    mFunctions[word] = std::move(function);
                }
            }

            WitType _fields(const std::string &end) {
                WitType record{WitType::Kind::Record, {}};
                while (!_accept(end)) {
                    _take();
                    _expect(":");
                    record.mParts.push_back(_type());
                    _accept(",");
                }
                return record;
            }

            std::shared_ptr<WitType> _type() {
                const std::string word = _take();
                if (word == "borrow" || word == "list" || word == "option" || word == "tuple") {
                    _expect("<");
                    WitType type{word == "list"     ? WitType::Kind::List
                                 : word == "option" ? WitType::Kind::Option
                                                    : WitType::Kind::Record,
                                 {}};
                    while (!_accept(">")) {
                        type.mParts.push_back(_type());
                        _accept(",");
                    }
                    return word == "borrow" ? type.mParts[0] : std::make_shared<WitType>(type);
                }
                return _named(word);
            }

            // an interface may use one further down
            std::shared_ptr<WitType> _named(const std::string &name) {
                std::shared_ptr<WitType> &type = mTypes[name];
                if (type == nullptr)
                    type = std::make_shared<WitType>();
                return type;
            }

            std::vector<std::string> mTokens;
            size_t mNext = 0;
            std::map<std::string, std::shared_ptr<WitType>> mTypes;
            std::map<std::string, WitFunction> mFunctions;
        };

        const char *watType(char type) {
            return type == 'i' ? "i32" : type == 'I' ? "i64" : type == 'f' ? "f32" : "f64";
        }

        std::string watSignature(const std::string &signature) {
            const size_t colon = signature.find(':');
            std::string out;
            for (size_t index = 0; index < colon; ++index)
                out += std::string(" (param ") + watType(signature[index]) + ")";
            if (colon + 1 < signature.size())
                out += std::string(" (result ") + watType(signature[colon + 1]) + ")";
            return out;
        }

        std::string constant(uint32_t value) {
            return "(i32.const " + std::to_string(value) + ")";
        }

        // what the server calls, in the order of WasmPlugin::Export
        const std::pair<const char *, const char *> CALLBACKS[] = {{"on-load", nullptr},
                                                                   {"on-enable", nullptr},
                                                                   {"on-disable", nullptr},
                                                                   {"on-event", "I:"},
                                                                   {"on-command", "iii:i"},
                                                                   {"on-task", "I:"},
                                                                   {"on-service", "iiii:i"},
                                                                   {"on-item-use", "iIi:i"},
                                                                   {"on-item-use-on-block", "iIiiiii:i"},
                                                                   {"on-block-interact", "iIiiii:i"},
                                                                   {"on-block-break", "iIiii:"},
                                                                   {"on-entity-tick", "iI:"},
                                                                   {"on-entity-interact", "iII:i"},
                                                                   {"on-window-close", "iIi:"},
                                                                   {"on-container-close", "iIi:"},
                                                                   {"on-middleware", "iIIiiii:"},
                                                                   {"on-service-values", "iiii:i"}};

        // the functions a guest imports: the tables and what drops a handle
        const std::vector<WasmImports::Definition> &everyImport() {
            static const std::vector<WasmImports::Definition> imports = [] {
                std::vector<WasmImports::Definition> all = WasmImports::all();
                all.push_back({"types", "[resource-drop]level", "i:", nullptr});
                all.push_back({"types", "[resource-drop]item", "i:", nullptr});
                return all;
            }();
            return imports;
        }

        std::string module() {
            const auto &imports = everyImport();
            std::ostringstream wat;
            wat << "(module\n";
            size_t service = imports.size();
            for (size_t index = 0; index < imports.size(); ++index) {
                const auto &import = imports[index];
                wat << "(import \"falcon:plugin/" << import.mInterface << "@" << WasmImports::PACKAGE_VERSIONS[0]
                    << "\" \"" << import.mName << "\" (func $i" << index << watSignature(import.mSignature) << "))\n";
                if (std::string(import.mName) == "call-service")
                    service = index;
            }
            require(service < imports.size(), "there is no call-service");
            wat << "(memory (export \"memory\") 128)\n(data (i32.const " << SERVICE_NAME << ") \"" << SERVICE << "\")\n"
                << "(data (i32.const " << HEAP_CELL << ") \"\\00\\00\\01\\00\")\n"
                << "(type $task (func))\n(table " << imports.size() << " funcref)\n(elem (i32.const 0)";
            for (size_t index = 0; index < imports.size(); ++index)
                wat << " $t" << index;
            wat << ")\n";

            for (size_t index = 0; index < imports.size(); ++index) {
                const std::string signature = imports[index].mSignature;
                const size_t colon = signature.find(':');
                std::string call = "(call $i" + std::to_string(index);
                for (size_t argument = 0; argument < colon; ++argument)
                    call += std::string(" (") + watType(signature[argument]) + ".load "
                            + constant(CALL_ARGUMENTS + (uint32_t) argument * 8) + ")";
                call += ")";
                if (colon + 1 < signature.size())
                    call = std::string("(") + watType(signature[colon + 1]) + ".store " + constant(CALL_RESULT) + " "
                           + call + ")";
                wat << "(func $t" << index << " " << call << ")\n";
            }

            wat << "(func (export \"cabi_realloc\") (param i32 i32 i32 i32) (result i32) (local $at i32)\n"
                << "  (local.set $at (i32.and (i32.add (i32.load " << constant(HEAP_CELL)
                << ") (i32.sub (local.get 2) (i32.const 1))) (i32.sub (i32.const 0) (local.get 2))))\n"
                << "  (i32.store " << constant(HEAP_CELL) << " (i32.add (local.get $at) (local.get 3)))\n"
                << "  (local.get $at))\n"
                << "(func (export \"" << PLUGIN << "on-enable\") (result i32) (i32.const 1))\n";

            for (size_t index = 0; index < std::size(CALLBACKS); ++index) {
                const auto &[name, signature] = CALLBACKS[index];
                if (signature == nullptr)
                    continue;
                const std::string types = signature;
                const size_t colon = types.find(':');
                wat << "(func (export \"" << PLUGIN << name << "\")" << watSignature(types) << "\n";
                // a token of 0 is the test that wants a function called
                if (std::string(name) == "on-task")
                    wat << "  (if (i64.eqz (local.get 0)) (then (call_indirect (type $task) (i32.load "
                        << constant(CALL_INDEX) << ")) (return)))\n";
                wat << "  (i32.store " << constant(CALLBACK_EXPORT) << " " << constant((uint32_t) index) << ")\n";
                for (size_t argument = 0; argument < colon; ++argument)
                    wat << "  (" << watType(types[argument]) << ".store "
                        << constant(CALLBACK_ARGUMENTS + (uint32_t) argument * 8) << " (local.get " << argument
                        << "))\n";
                wat << "  (call $i" << service << " " << constant(SERVICE_NAME) << " "
                    << constant((uint32_t) std::strlen(SERVICE)) << " (i32.const 0) (i32.const 0) "
                    << constant(SERVICE_RESULT) << ")\n";
                if (colon + 1 < types.size())
                    wat << "  (i32.load " << constant(CALLBACK_RESULT) << ")";
                wat << ")\n";
            }

            // its instances reach no function: the first block of the generator at 64 above the lowest height
            wat << "(func (export \"" << PLUGIN << "on-generate-chunk\")" << watSignature("iIiiii:i")
                << " (local $column i32)\n"
                << "  (memory.fill " << constant(CHUNK_BLOCKS)
                << " (i32.const 0) (i32.mul (local.get 5) (i32.const 512)))\n"
                << "  (loop $next\n"
                << "    (i32.store16 (i32.add " << constant(CHUNK_BLOCKS)
                << " (i32.mul (i32.add (i32.mul (local.get $column) (local.get 5)) (i32.const 64)) (i32.const 2)))"
                << " (i32.const 1))\n"
                << "    (local.set $column (i32.add (local.get $column) (i32.const 1)))\n"
                << "    (br_if $next (i32.lt_u (local.get $column) (i32.const 256))))\n"
                << "  (i32.store " << constant(CHUNK_RESULT) << " (i32.const 1))\n"
                << "  (i32.store " << constant(CHUNK_RESULT + 4) << " " << constant(CHUNK_BLOCKS) << ")\n"
                << "  (i32.store " << constant(CHUNK_RESULT + 8) << " (i32.mul (local.get 5) (i32.const 256)))\n"
                << "  (i32.store " << constant(CHUNK_RESULT + 12) << " (i32.const 0))\n"
                << "  (i32.store " << constant(CHUNK_RESULT + 16) << " (i32.const 0))\n"
                << "  " << constant(CHUNK_RESULT) << ")\n)";
            return wat.str();
        }

        std::string assemble(const std::string &wat) {
            wasm_byte_vec_t wasm;
            if (wasmtime_error_t *error = wasmtime_wat2wasm(wat.data(), wat.size(), &wasm)) {
                wasm_name_t message;
                wasmtime_error_message(error, &message);
                const std::string text(message.data, message.size);
                wasm_byte_vec_delete(&message);
                wasmtime_error_delete(error);
                throw std::runtime_error("the guest did not assemble: " + text);
            }
            std::string out(wasm.data, wasm.size);
            wasm_byte_vec_delete(&wasm);
            return out;
        }

        const std::string &everyFunction() {
            static const std::string bytes = assemble(module());
            return bytes;
        }

        size_t indexOf(const std::string &function) {
            static const std::map<std::string, size_t> indexes = [] {
                std::map<std::string, size_t> out;
                for (size_t index = 0; index < everyImport().size(); ++index)
                    out[everyImport()[index].mName] = index;
                return out;
            }();
            const auto found = indexes.find(function);
            require(found != indexes.end(), "no import " + function);
            return found->second;
        }

        bool isBytes(const WitType &type) {
            return type.mKind == WitType::Kind::List && type.mParts[0]->mKind == WitType::Kind::U8;
        }
    }

    bool WitValue::isBlank() const {
        return std::all_of(mList.begin(), mList.end(), [](const WitValue &value) { return value.isBlank(); })
               && mInteger == 0 && mReal == 0 && mText.empty();
    }

    int64_t WitValue::integer() const {
        require(mKind == Kind::Integer, describe() + " is no whole number");
        return mInteger;
    }

    double WitValue::real() const {
        require(mKind == Kind::Real || mKind == Kind::Integer, describe() + " is no number");
        return mKind == Kind::Real ? mReal : (double) mInteger;
    }

    const std::string &WitValue::text() const {
        require(mKind == Kind::Text, describe() + " is no text");
        return mText;
    }

    const std::vector<WitValue> &WitValue::list() const {
        require(mKind == Kind::List, describe() + " holds nothing");
        return mList;
    }

    bool WitValue::operator==(const WitValue &other) const {
        if ((mKind == Kind::Real || other.mKind == Kind::Real) && mKind != Kind::None && other.mKind != Kind::None)
            return std::fabs(real() - other.real()) < 1e-3;
        return mKind == other.mKind && mInteger == other.mInteger && mText == other.mText && mList == other.mList;
    }

    std::string WitValue::describe() const {
        switch (mKind) {
            case Kind::None:
                return "nothing";
            case Kind::Integer:
                return std::to_string(mInteger);
            case Kind::Real:
                return std::to_string(mReal);
            case Kind::Text:
                return "\"" + mText.substr(0, 200) + "\"";
            case Kind::List: {
                std::string out = "{";
                for (const WitValue &value: mList)
                    out += (out.size() > 1 ? ", " : "") + value.describe();
                return out + "}";
            }
        }
        return {};
    }

    struct WasmGuest::Codec {
        WasmGuest &mGuest;

        void store(const WitType &type, const WitValue &value, uint32_t address) {
            switch (type.mKind) {
                case WitType::Kind::Text:
                case WitType::Kind::List: {
                    const auto [data, count] = content(type, value);
                    mGuest._write(address, &data, 4);
                    mGuest._write(address + 4, &count, 4);
                    return;
                }
                case WitType::Kind::Option: {
                    const uint8_t present = value.present() ? 1 : 0;
                    mGuest._write(address, &present, 1);
                    if (present != 0)
                        store(*type.mParts[0], value, address + WitType::align(1, type.mParts[0]->alignment()));
                    return;
                }
                case WitType::Kind::Record: {
                    uint32_t offset = 0;
                    require(value.list().size() == type.mParts.size(), "a record of another size: " + value.describe());
                    for (size_t index = 0; index < type.mParts.size(); ++index) {
                        offset = WitType::align(offset, type.mParts[index]->alignment());
                        store(*type.mParts[index], value[index], address + offset);
                        offset += type.mParts[index]->size();
                    }
                    return;
                }
                case WitType::Kind::Variant: {
                    const auto which = (uint8_t) value[0].integer();
                    mGuest._write(address, &which, 1);
                    if (const auto &part = type.mParts.at(which))
                        store(*part, value[1], address + WitType::align(1, type.alignment()));
                    return;
                }
                default: {
                    const uint64_t word = wordOf(type, value);
                    mGuest._write(address, &word, type.size());
                }
            }
        }

        WitValue load(const WitType &type, uint32_t address) {
            switch (type.mKind) {
                case WitType::Kind::Text:
                case WitType::Kind::List: {
                    uint32_t list[2];
                    mGuest._read(address, list, sizeof(list));
                    if (type.mKind == WitType::Kind::Text || isBytes(type)) {
                        std::string text(list[1], '\0');
                        mGuest._read(list[0], text.data(), text.size());
                        return text;
                    }
                    require(list[0] % type.mParts[0]->alignment() == 0, "a list at an address of another alignment");
                    WitValue out = WitValue::of();
                    for (uint32_t index = 0; index < list[1]; ++index)
                        out.add(load(*type.mParts[0], list[0] + index * type.mParts[0]->size()));
                    return out;
                }
                case WitType::Kind::Option: {
                    uint8_t present = 0;
                    mGuest._read(address, &present, 1);
                    require(present <= 1, "an option that is neither there nor not");
                    if (present == 0)
                        return {};
                    return load(*type.mParts[0], address + WitType::align(1, type.mParts[0]->alignment()));
                }
                case WitType::Kind::Record: {
                    WitValue out = WitValue::of();
                    uint32_t offset = 0;
                    for (const auto &part: type.mParts) {
                        offset = WitType::align(offset, part->alignment());
                        out.add(load(*part, address + offset));
                        offset += part->size();
                    }
                    return out;
                }
                case WitType::Kind::Variant: {
                    uint8_t which = 0;
                    mGuest._read(address, &which, 1);
                    WitValue out = WitValue::of((int) which);
                    if (const auto &part = type.mParts.at(which))
                        out.add(load(*part, address + WitType::align(1, type.alignment())));
                    return out;
                }
                default: {
                    uint64_t word = 0;
                    mGuest._read(address, &word, type.size());
                    return valueOf(type, word);
                }
            }
        }

        void flatten(const WitType &type, const WitValue &value, std::vector<uint64_t> &words) {
            switch (type.mKind) {
                case WitType::Kind::Text:
                case WitType::Kind::List: {
                    const auto [data, count] = content(type, value);
                    words.push_back(data);
                    words.push_back(count);
                    return;
                }
                case WitType::Kind::Option: {
                    words.push_back(value.present() ? 1 : 0);
                    if (value.present()) {
                        flatten(*type.mParts[0], value, words);
                    } else {
                        std::string flat;
                        type.mParts[0]->flatten(flat);
                        words.resize(words.size() + flat.size());
                    }
                    return;
                }
                case WitType::Kind::Record:
                    require(value.list().size() == type.mParts.size(),
                            std::to_string(type.mParts.size()) + " values expected, not " + value.describe());
                    for (size_t index = 0; index < type.mParts.size(); ++index)
                        flatten(*type.mParts[index], value[index], words);
                    return;
                default:
                    words.push_back(wordOf(type, value));
            }
        }

        std::pair<uint32_t, uint32_t> content(const WitType &type, const WitValue &value) {
            if (type.mKind == WitType::Kind::Text || isBytes(type)) {
                const uint32_t address = mGuest._allocate((uint32_t) value.text().size(), 1);
                mGuest._write(address, value.text().data(), value.text().size());
                return {address, (uint32_t) value.text().size()};
            }
            const WitType &element = *type.mParts[0];
            const uint32_t address = mGuest._allocate((uint32_t) value.list().size() * element.size(),
                                                      element.alignment());
            for (size_t index = 0; index < value.list().size(); ++index)
                store(element, value[index], address + (uint32_t) index * element.size());
            return {address, (uint32_t) value.list().size()};
        }

        static uint64_t wordOf(const WitType &type, const WitValue &value) {
            uint64_t word = 0;
            if (type.mKind == WitType::Kind::F32) {
                const float number = (float) value.real();
                std::memcpy(&word, &number, 4);
            } else if (type.mKind == WitType::Kind::F64) {
                const double number = value.real();
                std::memcpy(&word, &number, 8);
            } else {
                word = (uint64_t) value.integer();
            }
            return word;
        }

        static WitValue valueOf(const WitType &type, uint64_t word) {
            switch (type.mKind) {
                case WitType::Kind::F32: {
                    float number = 0;
                    std::memcpy(&number, &word, 4);
                    return (double) number;
                }
                case WitType::Kind::F64: {
                    double number = 0;
                    std::memcpy(&number, &word, 8);
                    return number;
                }
                case WitType::Kind::S32:
                    return (int32_t) word;
                case WitType::Kind::Bool:
                    require((uint32_t) word <= 1, "a bool of " + std::to_string((uint32_t) word));
                    return (uint32_t) word;
                case WitType::Kind::S64:
                case WitType::Kind::U64:
                    return (int64_t) word;
                default:
                    return (uint32_t) word;
            }
        }
    };

    WasmGuest::WasmGuest(Server &server) : mServer(server) {
        require(server.plugin().services().provide(SERVICE,
                                                   [this](const std::string &) {
                                                       Callback callback{};
                                                       uint32_t which = 0;
                                                       _read(CALLBACK_EXPORT, &which, 4);
                                                       _read(CALLBACK_ARGUMENTS, callback.mArguments,
                                                             sizeof(callback.mArguments));
                                                       callback.mExport = (WasmPlugin::Export) which;
                                                       uint64_t result = 0;
                                                       try {
                                                           if (mHandler)
                                                               result = mHandler(callback);
                                                       } catch (const std::exception &error) {
                                                           // told once the guest is done
                                                           if (mProblem.empty())
                                                               mProblem = error.what();
                                                       }
                                                       _write(CALLBACK_RESULT, &result, 8);
                                                       return std::string();
                                                   }),
                "the service of the guest was refused");

        PluginManager &plugins = server.mOwner.getPluginManager();
        // one that replaces a stopped guest has a name of its own
        const size_t earlier = plugins.getPlugins().size();
        const std::string name = "Guest" + (earlier == 0 ? std::string() : std::to_string(earlier));
        const auto root = ServerPaths::getRoot() / ("guests-" + name);
        std::filesystem::create_directories(root / name);
        std::ofstream(root / name / "plugin.json")
                << R"({"name":")" << name << R"(","version":"3.2.1","main":"guest.wasm","runtime":"wasm"})";
        std::ofstream(root / name / "guest.wasm", std::ios::binary) << everyFunction();
        plugins.loadAll(root.string());
        plugins.enableAll();
        for (const auto &plugin: plugins.getPlugins()) {
            if (plugin->mDescription.mName == name && plugin->mEnabled)
                mPlugin = static_cast<WasmPlugin *>(plugin->mInstance.get());
        }
        require(mPlugin != nullptr, "the guest did not start");
    }

    WasmGuest::~WasmGuest() {
        mHandler = nullptr;
        mServer.mOwner.getPluginManager().disableAll();
        mServer.plugin().services().withdraw(SERVICE);
    }

    std::set<std::string> &WasmGuest::called() {
        static std::set<std::string> names;
        return names;
    }

    void WasmGuest::checkSignatures() {
        std::string wrong;
        size_t found = 0;
        for (const auto &import: WasmImports::all()) {
            const std::string name = import.mName;
            ++found;
            const WitFunction &function = WitFile::get().function(name);
            if (function.signature() != import.mSignature || function.mInterface != import.mInterface)
                wrong += "\n  " + name + ": " + import.mInterface + " " + import.mSignature + " instead of "
                         + function.mInterface + " " + function.signature();
        }
        require(wrong.empty(), "functions that are not as falcon.wit says:" + wrong);
        size_t imported = 0;
        for (const auto &[name, function]: WitFile::get().functions())
            imported += function.mInterface == "plugin" ? 0 : 1;
        same(found, imported, "the functions of falcon.wit the server gives");
    }

    uint64_t WasmGuest::returnText(const std::string &text) {
        const uint32_t list = _allocate(8, 4);
        const uint32_t words[] = {_allocate((uint32_t) text.size(), 1), (uint32_t) text.size()};
        _write(words[0], text.data(), text.size());
        _write(list, words, sizeof(words));
        return list;
    }

    std::string WasmGuest::readText(uint64_t address, uint64_t length) {
        std::string text((uint32_t) length, '\0');
        _read((uint32_t) address, text.data(), text.size());
        return text;
    }

    uint64_t WasmGuest::returnServiceValue(const WitValue &value) {
        const WitType &type = *WitFile::get().function("on-service-values").mResult;
        const uint32_t address = _allocate(type.size(), type.alignment());
        Codec{*this}.store(type, value, address);
        return address;
    }

    WitValue WasmGuest::readServiceValues(uint64_t address, uint64_t count) {
        const WitType &type = *WitFile::get().function("on-service-values").mResult;
        require(address % type.alignment() == 0, "the values are at an address of another alignment");
        WitValue values = WitValue::of();
        for (uint64_t index = 0; index < count; ++index)
            values.add(Codec{*this}.load(type, (uint32_t) (address + index * type.size())));
        return values;
    }

    bool WasmGuest::_run(size_t index, const std::vector<uint64_t> &words) {
        _write(CALL_ARGUMENTS, words.data(), words.size() * 8);
        const auto function = (uint32_t) index;
        _write(CALL_INDEX, &function, 4);
        wasmtime_val_raw_t token;
        token.i64 = 0;
        const PluginApiGuard::CallScope scope(&mPlugin->getPlugin());
        return mPlugin->call(WasmPlugin::Export::Task, &token, 1);
    }

    void WasmGuest::callWith(size_t index, uint64_t word) {
        const auto &import = WasmImports::all()[index];
        const std::string signature = import.mSignature;
        const size_t colon = signature.find(':');
        std::string wat = std::string("(module (import \"falcon:plugin/") + import.mInterface + "@"
                          + WasmImports::PACKAGE_VERSIONS[0] + "\" \"" + import.mName + "\" (func $i"
                          + watSignature(signature) + ")) (memory (export \"memory\") 4)"
                          + "(func (export \"cabi_realloc\") (param i32 i32 i32 i32) (result i32) (i32.const 131072))"
                          + "(func (export \"" + PLUGIN
                          + "on-task\") (param i64) (i64.store (i32.const 0) (local.get 0)) ";
        if (colon + 1 < signature.size())
            wat += "(drop ";
        wat += "(call $i";
        for (size_t argument = 0; argument < colon; ++argument)
            wat += std::string(" (") + watType(signature[argument]) + ".load (i32.const 0))";
        wat += colon + 1 < signature.size() ? "))))" : ")))";

        PluginManager &manager = PluginManager::getInstance();
        auto &loaded = const_cast<std::vector<std::unique_ptr<LoadedPlugin>> &>(manager.getPlugins());
        LoadedPlugin &plugin = *loaded.emplace_back(std::make_unique<LoadedPlugin>());
        plugin.mDescription.mName = "Words";
        plugin.mDescription.mRuntime = "wasm";
        plugin.mDescription.mMain = "words.wasm";
        plugin.mDirectory = ServerPaths::getRoot().string();
        plugin.mDataFolder = (ServerPaths::getRoot() / "words").string();
        std::filesystem::create_directories(plugin.mDataFolder);
        plugin.mEnabled = true;
        std::ofstream(ServerPaths::getRoot() / "words.wasm", std::ios::binary) << assemble(wat);
        require(WasmHost::load(plugin), "the guest did not start");
        wasmtime_val_raw_t token;
        token.i64 = (int64_t) word;
        {
            const PluginApiGuard::CallScope scope(&plugin);
            static_cast<WasmPlugin *>(plugin.mInstance.get())->call(WasmPlugin::Export::Task, &token, 1);
        }
        manager.disableAll();
        loaded.clear();
    }

    WitValue WasmGuest::_call(const std::string &name, const std::vector<WitValue> &arguments) {
        const size_t index = indexOf(name);
        called().insert(name);
        if (name.starts_with("[resource-drop]")) {
            require(_run(index, {(uint64_t) arguments.at(0).integer()}), name + " trapped");
            return {};
        }

        const WitFunction &function = WitFile::get().function(name);
        if (mDepth == 0)
            _write(HEAP_CELL, &HEAP, 4);
        Codec codec{*this};
        WitValue parameters = WitValue::of();
        for (const WitValue &argument: arguments)
            parameters.add(argument);
        std::vector<uint64_t> words;
        try {
            if (function.spillsParameters()) {
                const uint32_t address = _allocate(function.mParameters.size(), function.mParameters.alignment());
                codec.store(function.mParameters, parameters, address);
                words.push_back(address);
            } else {
                codec.flatten(function.mParameters, parameters, words);
            }
        } catch (const std::exception &error) {
            throw std::runtime_error(name + ": " + error.what());
        }
        uint32_t result = CALL_RESULT;
        if (function.returnsPointer()) {
            result = _allocate(function.mResult->size(), function.mResult->alignment());
            // what the server leaves unwritten is seen
            const std::string noise(function.mResult->size(), '\xa5');
            _write(result, noise.data(), noise.size());
            words.push_back(result);
        }

        ++mDepth;
        const bool alive = _run(index, words);
        --mDepth;
        require(alive, name + " trapped");
        if (mDepth == 0 && !mProblem.empty()) {
            const std::string problem = std::exchange(mProblem, {});
            throw std::runtime_error(name + ": " + problem);
        }
        if (function.mResult == nullptr)
            return {};
        if (function.returnsPointer())
            return codec.load(*function.mResult, result);
        uint64_t word = 0;
        _read(CALL_RESULT, &word, 8);
        return Codec::valueOf(*function.mResult, word);
    }

    uint32_t WasmGuest::_allocate(uint32_t size, uint32_t alignment) {
        uint32_t next = 0;
        _read(HEAP_CELL, &next, 4);
        const uint32_t address = WitType::align(next, alignment);
        next = address + size;
        _write(HEAP_CELL, &next, 4);
        return address;
    }

    void WasmGuest::_write(uint32_t address, const void *data, size_t size) {
        size_t memory = 0;
        uint8_t *bytes = mPlugin->memoryData(memory);
        require((uint64_t) address + size <= memory, "the test wrote past the guest's memory");
        if (size != 0)
            std::memcpy(bytes + address, data, size);
    }

    void WasmGuest::_read(uint32_t address, void *data, size_t size) {
        size_t memory = 0;
        const uint8_t *bytes = mPlugin->memoryData(memory);
        require((uint64_t) address + size <= memory, "the server gave the guest an address out of its memory");
        if (size != 0)
            std::memcpy(data, bytes + address, size);
    }
}
