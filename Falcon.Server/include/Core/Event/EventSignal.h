#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <utility>
#include <vector>

template <typename T>
class EventSignal {
public:
    using Handler = std::function<void(T &)>;

    // last: stays behind every handler subscribed without it, whenever those subscribe
    uint32_t subscribe(Handler handler, bool last = false) {
        const uint32_t id = mNextId++;
        auto position = mEntries.end();
        if (!last) {
            while (position != mEntries.begin() && std::prev(position)->mLast)
                --position;
        }
        mEntries.insert(position, Entry{id, std::move(handler), last});
        return id;
    }

    void unsubscribe(uint32_t id) {
        for (auto it = mEntries.begin(); it != mEntries.end(); ++it) {
            if (it->mId == id) {
                mEntries.erase(it);
                return;
            }
        }
    }

    void emit(T &event) {
        if (mEntries.empty())
            return;

        const std::vector<Entry> snapshot = mEntries;
        for (const Entry &entry: snapshot)
            entry.mHandler(event);
    }

    bool hasSubscribers() const {
        return !mEntries.empty();
    }

    size_t subscriberCount() const {
        return mEntries.size();
    }

    void clear() {
        mEntries.clear();
    }

private:
    struct Entry {
        uint32_t mId;
        Handler mHandler;
        bool mLast;
    };

    std::vector<Entry> mEntries;
    uint32_t mNextId = 1;
};
