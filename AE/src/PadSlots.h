#pragma once
// Which controller slots are worth asking. An empty slot costs more to query than a full one, so it is only asked
// again every couple of seconds. Plain logic.
namespace Scintilla::Pad {

inline constexpr double kRecheckSeconds = 2.0;
inline constexpr unsigned kSlots = 4;

class Slots {
public:
    bool Ask(unsigned slot, double now) const { return slot < kSlots && (connected_[slot] || now >= next_[slot]); }
    void Answer(unsigned slot, bool connected, double now) {
        if (slot >= kSlots) return;
        connected_[slot] = connected;
        // Spread out, so the empty ones are not all asked in the same frame.
        if (!connected) next_[slot] = now + kRecheckSeconds + 0.1 * slot;
    }

private:
    bool connected_[kSlots]{};
    double next_[kSlots]{};
};

}
