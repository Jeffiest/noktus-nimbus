#pragma once

#include <functional>
#include <utility>
#include <vector>

/**
 * A control's signals (Godot's signals): what it says happened, which screens connect to now and scripts by the same name later.
 */
namespace dc::ui::node {

/**
 * A named happening a control emits, with its arguments: callbacks connect to it and are called in the order they connected. A callback
 * may disconnect itself, or connect others, while the signal is being emitted; those take effect from the next emission.
 */
template <typename... Args>
class Signal {
public:
    using Callback = std::function<void(Args...)>;

    /** Connects a callback; the number returned disconnects it. */
    int Connect(Callback callback) {
        const int id = m_next++;
        m_slots.push_back({id, std::move(callback)});
        return id;
    }

    /** Disconnects the callback Connect returned this number for; nothing for one already gone. */
    void Disconnect(int id) {
        for (Slot &slot : m_slots) {
            if (slot.id == id) {
                slot.callback = nullptr;
            }
        }
        if (m_emitting == 0) {
            Prune();
        }
    }

    /** Calls every connected callback with these arguments. */
    void Emit(Args... args) {
        m_emitting++;
        const std::size_t count = m_slots.size(); // a callback connected now waits for the next emission
        for (std::size_t i = 0; i < count; i++) {
            if (m_slots[i].callback) {
                Callback callback = m_slots[i].callback; // a copy: the callback may disconnect or connect while it runs
                callback(args...);
            }
        }
        if (--m_emitting == 0) {
            Prune();
        }
    }

    /** Whether anything is connected. */
    bool Connected() const {
        for (const Slot &slot : m_slots) {
            if (slot.callback) {
                return true;
            }
        }
        return false;
    }

private:
    struct Slot {
        int      id;
        Callback callback;
    };

    void Prune() {
        std::erase_if(m_slots, [](const Slot &slot) { return !slot.callback; });
    }

    std::vector<Slot> m_slots;
    int               m_next = 1;
    int               m_emitting = 0;
};

} // namespace dc::ui::node
