#include "Core/Utility/BinaryStream.h"
#include "Core/Utility/ReadOnlyBinaryStream.h"
#include "Protocol/Types/EntityFlagSet.h"

#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>

namespace {
    bool expect(bool condition, const char *message) {
        if (!condition)
            std::cout << message << '\n';
        return condition;
    }

    std::string encode(const std::vector<bool> &flags) {
        BinaryStream stream;
        EntityFlagCodec::writeFlags(stream, flags);
        return stream.getBuffer();
    }

    std::vector<bool> flagsWith(size_t total, std::initializer_list<size_t> set) {
        std::vector<bool> flags(total, false);
        for (size_t index: set)
            flags[index] = true;
        return flags;
    }
}

int main() {
    // the bitset is a varint: nothing follows the byte without a continuation bit
    bool ok = expect(encode(flagsWith(128, {})) == std::string(1, '\0'),
                     "no set flag did not write a single zero byte");
    ok = expect(encode(flagsWith(128, {0})) == std::string("\x01", 1), "only the first flag did not write one byte")
         && ok;
    ok = expect(encode(flagsWith(128, {7})) == std::string("\x80\x01", 2), "flag 7 did not write two bytes") && ok;

    const std::vector<bool> written = flagsWith(128, {3, 40, 99});
    ReadOnlyBinaryStream stream(encode(written));
    const std::vector<bool> read = EntityFlagCodec::readFlags(stream);
    bool same = stream.getRemainingLength() == 0;
    for (size_t index = 0; index < written.size(); ++index)
        same = same && (index < read.size() ? read[index] : false) == written[index];
    ok = expect(same, "the flags did not read back to the same set, ending at the last byte") && ok;

    if (ok)
        std::cout << "entity flag checks passed\n";
    return ok ? 0 : 1;
}
