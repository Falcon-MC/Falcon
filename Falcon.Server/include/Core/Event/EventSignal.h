#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>
#include <vector>

template <typename T>
class EventSignal {
public:
    using Handler = std::function<void(T &)>;

    EventSignal() = default;

    EventSignal(const EventSignal &other) : mNextId(other.mNextId) {
        mEntries.reserve(other.mEntries.size());
        for (const auto &entry: other.mEntries)
            mEntries.push_back(std::make_shared<Entry>(*entry));
    }

    EventSignal(EventSignal &&) noexcept = default;

    EventSignal &operator=(EventSignal other) {
        clear();
        mEntries.swap(other.mEntries);
        mNextId = other.mNextId;
        return *this;
    }

    // last: stays behind every handler subscribed without it, whenever those subscribe
    uint32_t subscribe(Handler handler, bool last = false) {
        const uint32_t id = mNextId++;
        auto position = mEntries.end();
        if (!last) {
            while (position != mEntries.begin() && (*std::prev(position))->mLast)
                --position;
        }
        mEntries.insert(position, std::make_shared<Entry>(Entry{id, std::move(handler), last}));
        return id;
    }

    void unsubscribe(uint32_t id) {
        for (auto it = mEntries.begin(); it != mEntries.end(); ++it) {
            if ((*it)->mId == id) {
                auto removed = std::move(*it);
                removed->mActive = false;
                mEntries.erase(it);
                return;
            }
        }
    }

    void emit(T &event) {
        if (mEntries.empty())
            return;

        // keep the same callable alive until it returns, including when it unsubscribes itself
        const auto snapshot = mEntries;
        for (const auto &entry: snapshot) {
            if (entry->mActive)
                entry->mHandler(event);
        }
    }

    bool hasSubscribers() const {
        return !mEntries.empty();
    }

    size_t subscriberCount() const {
        return mEntries.size();
    }

    void clear() {
        std::vector<std::shared_ptr<Entry>> removed;
        removed.swap(mEntries);
        for (const auto &entry: removed)
            entry->mActive = false;
    }

private:
    struct Entry {
        uint32_t mId;
        Handler mHandler;
        bool mLast;
        bool mActive = true;
    };

    std::vector<std::shared_ptr<Entry>> mEntries;
    uint32_t mNextId = 1;
};
