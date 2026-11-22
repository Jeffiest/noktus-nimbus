#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace noktus {

// Works out when a frame will be seen, and where in the game that moment falls. Pure logic: every time here is seconds on one steady clock, given by the caller.
// Nothing assumes frames come at a fixed interval, so a variable refresh display or an unlocked frame rate takes the same path as a fixed one.

/** Follows when frames reach the display, to say when the next one will. */
class DisplayClock {
public:
    /** A frame reached the display at this time. Giving its number lets what it was promised be put right: see NoteDrawn. */
    void NoteShown(double at, std::uint64_t frame = 0);

    /** When a frame begun now, taking this long to draw, with this many queued ahead of the display, will be seen. */
    double NextShow(double now, double draw_time, int frames_ahead = 1) const;

    /** A frame, numbered above 0, was drawn for this time, as NextShow said. The counting goes on from it, and when it's shown, any whole refreshes it's out by are put right. */
    void NoteDrawn(double show, std::uint64_t frame);

    /** Frames are about to come some other way, so what's been learnt about them no longer holds. What's been counted as missed stays counted. */
    void ForgetTiming();

    /** Whether enough frames have been seen to tell the refresh, and frames land on a grid of them rather than as they finish. */
    bool Measured() const { return gap_count_ >= kGapsToMeasure && !variable_; }

    /** For pictures this far apart, whether this refresh brings a new one rather than showing the last again. Once a refresh, when Measured. */
    bool NewPicture(double spacing);

    /** The next refresh brings a new picture, however long since the last. */
    void StopHolding() {
        refreshes_owed_ = 0.0;
        refreshes_gone_ = 0.0;
    }

    /** A frame went to the display and when it got there will never be known. The gap to the next one seen covers it, so that gap says nothing of the refresh, and it isn't counted twice. */
    void NoteUnseen() {
        refreshes_gone_ += 1.0;
        unseen_ += 1.0;
    }

    /** The time between frames at the moment, or 0 before it's known. */
    double Interval() const { return interval_; }

    /** Frames that took more than one refresh to arrive. */
    std::uint64_t Missed() const { return missed_; }

    /** Whether frames are being shown as they finish, as on a variable refresh display or an unlocked frame rate, rather than on a fixed grid. */
    bool Variable() const { return variable_; }

private:
    static constexpr std::size_t kGapsToMeasure = 16;

    double        shown_ = 0.0; // smoothed: a timestamp read after waking carries the scheduler's noise
    double        interval_ = 0.0;
    void   NoteGap(double gap);

    std::array<double, 64> gaps_{}; // the latest, going round
    std::size_t            gap_count_ = 0;
    int                    votes_ = 0; // frames that looked variable, less those that didn't, within limits
    bool                   variable_ = false;
    double        last_raw_ = 0.0;
    double        promised_ = 0.0; // when the latest frame drawn should be seen
    struct Promise {
        std::uint64_t frame = 0;
        double        show = 0.0;
    };
    std::array<Promise, 4> waiting_{}; // the latest frames drawn, going round: a frame may never be reported, so they're found by number, not by order
    int           count_ = 0;
    double        refreshes_owed_ = 0.0; // before the next new picture
    double        refreshes_gone_ = 0.0; // seen since NewPicture last asked
    double        unseen_ = 0.0;         // frames since the last seen, already in that
    std::uint64_t missed_ = 0;
};

/**
 * Picks when each frame should be seen, for a display told the time it should show a frame, and how early its drawing has to begin. A fixed refresh only, whose length it's told: where the
 * refreshes fall comes from when frames really reached the display. Every time is seconds on one clock.
 */
class PresentSchedule {
public:
    /** How long a refresh lasts. */
    void SetRefresh(double seconds) { refresh_ = seconds; }
    double Refresh() const { return refresh_; }

    /** Whether a frame has been seen, so that where the refreshes fall is known. */
    bool Ready() const { return refresh_ > 0.0 && refresh_seen_ > 0.0; }

    /** When a frame begun now should be seen, for pictures this far apart. 0, or anything less than a refresh, is every refresh. Each frame asks once, in order. */
    double Next(double now, double spacing);

    /** How many images the display has. Frames can only be so far ahead of it. */
    void SetImages(std::size_t images) { images_ = images; }

    /** The frame Next was last asked about was never sent. */
    void TakeBack();

    /** How long before it's seen a frame's drawing has to begin. */
    double Lead() const;

    /** A frame reached the display, having been ready at that time, or 0 if that isn't known. Target is what it was aimed at, or 0 if it wasn't aimed. In the order they were shown. */
    void NoteShown(double target, double shown, double ready);

    /** Frames are about to go to another swapchain. What's been counted stays counted, and so does how long drawing takes. */
    void Forget() {
        refresh_ = 0.0;
        refresh_seen_ = 0.0;
        last_wanted_ = 0.0;
        moved_after_ = 0.0;
        lead_raised_after_ = 0.0;
        previous_wanted_ = 0.0;
        lead_held_ = 0.0;
        previous_lead_held_ = 0.0;
        gave_up_ = false;
        late_run_ = 0;
    }

    /** Times frames began to be seen on a later refresh than they were aimed at, or gave up on the one due. */
    std::uint64_t Missed() const { return missed_; }

private:
    double MostLead() const;

    double        refresh_ = 0.0;
    double        refresh_seen_ = 0.0; // when a refresh began, from the latest frame seen
    double        last_wanted_ = 0.0;  // not rounded to a refresh, so that a spacing that isn't a whole number of them keeps its average
    double        lead_ = 0.0125; // what a town has been seen to need: it's the frames before the first slow one that this saves
    double        previous_wanted_ = 0.0;
    double        lead_held_ = 0.0;          // what the last frame was held to: a lead that's risen since reaches frames as they catch up to it
    double        previous_lead_held_ = 0.0;
    double        step_ = 0.0;         // between pictures, as last asked
    bool          gave_up_ = false;    // the frame last asked about gave up on the refresh due
    std::size_t   images_ = 0;
    double        moved_after_ = 0.0;  // frames aimed at this or sooner were sent before times last moved
    double        lead_raised_after_ = 0.0; // and before the lead last rose, so they can't say it needs to rise again
    int           late_run_ = 0;
    std::uint64_t missed_ = 0;
};

/** Where a frame stands between the last two ticks played. */
struct TickMoment {
    float moment = 1.0f; /**< 0 is the tick before, 1 the last tick. */
    bool  held = false;  /**< The next tick was wanted and hadn't come, so this stops at the last one rather than wait for it. */
};

/**
 * Maps real time onto the game's ticks. A frame stands a little behind the newest tick, so that the ticks either side of its moment already exist when it's drawn. A tick that
 * has arrived waits to be played until frames reach it: played early, its pair would no longer hold the moment wanted, and motion would stop at every tick.
 */
class TickClock {
public:
    /** How long a tick should last, to go by until enough have arrived to measure. A game that falls behind ticks more slowly, so it's only a starting point. */
    void SetTickLength(double seconds) { tick_length_ = declared_length_ = seconds; }

    /** How long ticks are really lasting. */
    double TickLength() const { return tick_length_; }

    /** How far behind to stand, in ticks, on top of what's unavoidable: more is steadier when ticks arrive unevenly, less answers input sooner. */
    void SetCushion(double ticks) { cushion_ = ticks; }

    /** A tick arrived at this time. */
    void NoteTick(double at);

    /** Whether a frame seen at this time, this long after it's drawn, needs a tick past the last one played. */
    bool WantsNextTick(double show, double lead) const;

    /** The next tick has been played. */
    void NotePlayed() { played_++; }

    /** Where a frame seen at this time stands. Each frame asks once, in order. */
    TickMoment MomentAt(double show, double lead);

    /** Frames held at the last tick. */
    std::uint64_t Held() const { return held_; }

private:
    double Wanted(double show, double lead) const;

    double                 declared_length_ = 1.0 / 60.0;
    double                 tick_length_ = 1.0 / 60.0;
    double                 cushion_ = 0.1;
    double                 latest_ = 0.0;   // when the newest tick arrived, by the smoothed clock
    double                 last_raw_ = 0.0;
    std::array<double, 32> gaps_{};         // the latest, going round
    std::uint64_t          arrived_ = 0;    // ticks that have
    std::uint64_t          played_ = 0;     // ticks played, so the newest is this less one
    double                 position_ = 0.0; // where the last frame stood, in ticks: motion never goes backwards
    double                 last_show_ = 0.0;
    bool                   placed_ = false;
    std::uint64_t          held_ = 0;
};

} // namespace noktus
