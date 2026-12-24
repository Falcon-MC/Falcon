#pragma once

#include <mutex>
#include <unordered_set>

// the objects of one type that exist now: a raw pointer handed out as a handle is checked here before use.
// a freed address can be reused by a new object, so this tells a live object from freed memory, not identity
template <typename T>
class LiveSet {
public:
    void add(const T *object) {
        std::lock_guard<std::mutex> lock(mMutex);
        mObjects.insert(object);
    }

    void remove(const T *object) {
        std::lock_guard<std::mutex> lock(mMutex);
        mObjects.erase(object);
    }

    bool contains(const T *object) const {
        if (object == nullptr)
            return false;
        std::lock_guard<std::mutex> lock(mMutex);
        return mObjects.count(object) != 0;
    }

    // removes and reports ownership in one lock: contains() then remove() would let two threads both win
    bool take(const T *object) {
        if (object == nullptr)
            return false;
        std::lock_guard<std::mutex> lock(mMutex);
        return mObjects.erase(object) != 0;
    }

    template <typename Predicate>
    bool any(Predicate predicate) const {
        std::lock_guard<std::mutex> lock(mMutex);
        for (const T *object: mObjects) {
            if (predicate(*object))
                return true;
        }
        return false;
    }

private:
    mutable std::mutex mMutex;
    std::unordered_set<const T *> mObjects;
};
