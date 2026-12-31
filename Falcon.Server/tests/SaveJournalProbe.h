#pragma once

#include "World/Level/Storage/SaveJournal.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>

// holds the saves started while it lives before they reach the disk, as a slow disk does
class SaveJournalProbe {
public:
    SaveJournalProbe() {
        SaveJournal::sBeforeWrite = [released = mRelease.get_future().share(), expired = mExpired] {
            // a caller that waits for the disk would never release it
            if (released.wait_for(std::chrono::seconds(10)) != std::future_status::ready)
                *expired = true;
        };
    }

    ~SaveJournalProbe() {
        mRelease.set_value();
        SaveJournal::waitForWrites();
        SaveJournal::sBeforeWrite = nullptr;
    }

    SaveJournalProbe(const SaveJournalProbe &) = delete;
    SaveJournalProbe &operator=(const SaveJournalProbe &) = delete;

    bool expired() const {
        return *mExpired;
    }

private:
    std::promise<void> mRelease;
    std::shared_ptr<std::atomic<bool>> mExpired = std::make_shared<std::atomic<bool>>(false);
};
