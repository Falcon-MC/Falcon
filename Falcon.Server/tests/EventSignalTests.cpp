#include "Core/Event/EventSignal.h"

#include <stdexcept>
#include <vector>

namespace {
    void require(bool condition, const char *message) {
        if (!condition)
            throw std::runtime_error(message);
    }

    void removesCallbacksDuringEmission() {
        EventSignal<int> signal;
        std::vector<int> calls;
        uint32_t first = 0;
        uint32_t removed = 0;
        signal.subscribe([&](int &) { calls.push_back(4); }, true);
        first = signal.subscribe([&](int &value) {
            calls.push_back(1);
            signal.unsubscribe(first);
            signal.unsubscribe(removed);
            signal.subscribe([&](int &) { calls.push_back(3); });
            signal.emit(value);
        });
        removed = signal.subscribe([&](int &) { calls.push_back(2); });

        int value = 0;
        signal.emit(value);
        require(calls == std::vector<int>({1, 3, 4, 4}), "emission order changed after removal and nested emission");
        calls.clear();
        signal.emit(value);
        require(calls == std::vector<int>({3, 4}), "the next emission saw a removed listener");
    }

    void retainsCallbackState() {
        EventSignal<int> signal;
        signal.subscribe([count = 0](int &value) mutable { value = ++count; });
        int value = 0;
        signal.emit(value);
        require(value == 1, "the first emission did not invoke the handler");
        signal.emit(value);
        require(value == 2, "the callback lost its state between emissions");
    }

    void clearSkipsPendingCallbacks() {
        EventSignal<int> signal;
        signal.subscribe([&](int &value) {
            signal.clear();
            value = 1;
        });
        signal.subscribe([](int &value) { value = 2; });
        int value = 0;
        signal.emit(value);
        require(value == 1 && !signal.hasSubscribers(), "clear did not skip the pending callback");
    }

    void copiesHaveIndependentSubscriptions() {
        EventSignal<int> original;
        const uint32_t id = original.subscribe([count = 0](int &value) mutable { value = ++count; });
        EventSignal<int> copy = original;
        int value = 0;
        original.emit(value);
        copy.emit(value);
        require(value == 1, "a copied signal shared mutable callback state");
        original.unsubscribe(id);
        copy.emit(value);
        require(value == 2, "removal affected another signal");
    }
}

int main() {
    removesCallbacksDuringEmission();
    retainsCallbackState();
    clearSkipsPendingCallbacks();
    copiesHaveIndependentSubscriptions();
}
