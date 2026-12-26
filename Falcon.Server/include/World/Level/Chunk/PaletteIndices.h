#pragma once

#include "World/Level/Chunk/RawPack.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// bit-packed in 32-bit words like the Bedrock storage format; widths 1, 2, 4, 8, 16 only: a lookup is
// two shifts and a mask; the largest allocation of a loaded chunk, and all-zero storage keeps no words
class PaletteIndices {
public:
    bool empty() const {
        return mCount == 0;
    }

    uint16_t operator[](size_t index) const {
        if (mWords.empty())
            return 0;

        const size_t bit = index << mWidthLog2;
        const uint32_t word = mWords[bit >> 5];
        return (uint16_t) ((word >> (bit & 31)) & _mask(mWidthLog2));
    }

    void set(size_t index, uint16_t value) {
        if (mWords.empty()) {
            if (value == 0)
                return;

            mWords.assign(_wordCount(mCount, mWidthLog2), 0);
        }
        if (value > _mask(mWidthLog2))
            _widen(_widthFor(value));

        const size_t bit = index << mWidthLog2;
        uint32_t &word = mWords[bit >> 5];
        const uint32_t shift = (uint32_t) (bit & 31);
        word = (word & ~(_mask(mWidthLog2) << shift)) | ((uint32_t) value << shift);
    }

    // Eight aligned indices fit in a single word at widths of one, two or four bits.
    void setEight(size_t index, uint16_t value) {
        if ((index & 7) != 0 || mWords.empty() || mWidthLog2 > 2 || value > _mask(mWidthLog2)) {
            for (size_t i = 0; i < 8; ++i)
                set(index + i, value);
            return;
        }

        const uint32_t pattern = mWidthLog2 == 0 ? 0xffu : mWidthLog2 == 1 ? 0x5555u : 0x11111111u;
        const size_t bit = index << mWidthLog2;
        const uint32_t shift = (uint32_t) (bit & 31);
        uint32_t &word = mWords[bit >> 5];
        word = (word & ~((pattern * _mask(mWidthLog2)) << shift)) | ((pattern * value) << shift);
    }

    void assign(size_t count, uint16_t value) {
        clear();
        mCount = count;
        mWidthLog2 = _widthFor(value);
        if (value == 0)
            return;

        uint32_t word = 0;
        for (uint32_t slot = 0; slot < (1u << (5 - mWidthLog2)); ++slot)
            word |= (uint32_t) value << (slot << mWidthLog2);
        mWords.assign(_wordCount(count, mWidthLog2), word);
    }

    // disk words can be adopted directly when the largest index needs exactly this width
    void assignPacked(size_t count, uint32_t bits, const uint32_t *words, uint16_t largest) {
        assign(count, 0);
        if (largest == 0)
            return;

        mWidthLog2 = _widthFor(largest);
        if (bitsPerIndex() == bits) {
            mWords.assign(words, words + _wordCount(count, mWidthLog2));
            return;
        }

        const size_t perWord = 32 / bits;
        const uint32_t mask = (1u << bits) - 1u;
        for (size_t i = 0; i < count; ++i)
            set(i, (uint16_t) ((words[i / perWord] >> (i % perWord * bits)) & mask));
    }

    void assignDecoded(size_t count, const uint16_t *values, uint16_t largest) {
        assign(count, 0);
        if (largest == 0)
            return;

        mWidthLog2 = _widthFor(largest);
        mWords.resize(_wordCount(count, mWidthLog2));
        switch (mWidthLog2) {
            case 0: _pack<1>(values); break;
            case 1: _pack<2>(values); break;
            case 2: _pack<4>(values); break;
            case 3: _pack<8>(values); break;
            case 4: _pack<16>(values); break;
        }
    }

    // words() hold the indices in the Bedrock storage layout at this width
    uint32_t bitsPerIndex() const {
        return 1u << mWidthLog2;
    }

    // empty while every index is zero
    const std::vector<uint32_t> &words() const {
        return mWords;
    }

    void packRaw(std::string &out) const {
        RawPack::put(out, (uint32_t) mCount);
        RawPack::put(out, (uint8_t) mWidthLog2);
        RawPack::putVector(out, mWords);
    }

    bool unpackRaw(RawPack::Reader &in) {
        uint32_t count = 0;
        uint8_t widthLog2 = 0;
        if (!in.get(count) || !in.get(widthLog2) || widthLog2 > 4 || !in.getVector(mWords))
            return false;

        mCount = count;
        mWidthLog2 = widthLog2;
        return mWords.empty() || mWords.size() == _wordCount(mCount, mWidthLog2);
    }

    // releases the storage, unlike std::vector::clear()
    void clear() {
        std::vector<uint32_t>().swap(mWords);
        mCount = 0;
        mWidthLog2 = 0;
    }

private:
    template<int Bits>
    void _pack(const uint16_t *values) {
        constexpr size_t perWord = 32 / Bits;
        size_t index = 0;
        for (uint32_t &word: mWords) {
            uint32_t packed = 0;
            for (size_t slot = 0; slot < perWord && index < mCount; ++slot)
                packed |= (uint32_t) values[index++] << (slot * Bits);
            word = packed;
        }
    }

    static uint32_t _mask(uint32_t widthLog2) {
        return (1u << (1u << widthLog2)) - 1u;
    }

    static uint32_t _widthFor(uint16_t value) {
        uint32_t widthLog2 = 0;
        while (value > _mask(widthLog2))
            ++widthLog2;
        return widthLog2;
    }

    static size_t _wordCount(size_t count, uint32_t widthLog2) {
        const size_t perWord = (size_t) 1 << (5 - widthLog2);
        return (count + perWord - 1) / perWord;
    }

    // doubling the width spreads the low and high halves into separate words
    static uint32_t _spread(uint32_t value, uint32_t bits) {
        value &= 0xffffu;
        value = (value | (value << 8)) & 0x00ff00ffu;
        if (bits < 8)
            value = (value | (value << 4)) & 0x0f0f0f0fu;
        if (bits < 4)
            value = (value | (value << 2)) & 0x33333333u;
        if (bits < 2)
            value = (value | (value << 1)) & 0x55555555u;
        return value;
    }

    // word by word: generation widens sections often, a set() per index made it a hot spot
    void _widen(uint32_t widthLog2) {
        std::vector<uint32_t> wider(_wordCount(mCount, widthLog2), 0);
        const uint32_t oldBits = 1u << mWidthLog2;
        if (widthLog2 == mWidthLog2 + 1 && wider.size() == 2 * mWords.size()) {
            for (size_t i = 0; i < mWords.size(); ++i) {
                wider[2 * i] = _spread(mWords[i], oldBits);
                wider[2 * i + 1] = _spread(mWords[i] >> 16, oldBits);
            }
            mWords = std::move(wider);
            mWidthLog2 = widthLog2;
            return;
        }

        const uint32_t oldMask = _mask(mWidthLog2);
        const size_t perOld = (size_t) 1 << (5 - mWidthLog2);
        const uint32_t newLog2 = 5 - widthLog2;
        const size_t newSlot = ((size_t) 1 << newLog2) - 1;
        for (size_t word = 0; word < mWords.size(); ++word) {
            const uint32_t packed = mWords[word];
            if (packed == 0)
                continue;
            for (size_t slot = 0; slot < perOld; ++slot) {
                const size_t index = word * perOld + slot;
                const uint32_t value = (packed >> (slot * oldBits)) & oldMask;
                if (value != 0 && index < mCount)
                    wider[index >> newLog2] |= value << ((index & newSlot) << widthLog2);
            }
        }
        mWords = std::move(wider);
        mWidthLog2 = widthLog2;
    }

    std::vector<uint32_t> mWords;
    size_t mCount = 0;
    uint32_t mWidthLog2 = 0;
};
