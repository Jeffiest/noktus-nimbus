#include "pacing.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace noktus {

namespace {

// How much of each new reading reaches the estimates. Small, since the readings carry noise and the true values change slowly.
constexpr double kPhaseFollow = 0.1;
constexpr double kIntervalFollow = 0.05;
constexpr double kAnchorFollow = 0.05;

// How far a typical gap must stray from a whole number of refreshes, as a part of one, for a display to count as off the grid.
constexpr double kVariableFrom = 0.08;

// How far the interval may be from the refresh the gaps show, as a part of it, before it's put right at once. Wide, since noise makes the shorter gaps read short.
constexpr double kIntervalWrong = 0.3;

// A gap this many times the typical one isn't a tick but a stop.
constexpr double kLoadGap = 4.0;

// How far a measured tick may be from the one declared, as a multiple.
constexpr double kTickLengthRange = 4.0;

// Frames of agreement it takes to change from one kind of display to the other.
constexpr int kMostVotes = 100;

// A reading taken after waking strays by this much on its own, in seconds.
constexpr double kTimestampNoise = 0.0006;

// How far past a refresh a frame may be ready and still be counted on to make it, and how many refreshes ahead of the frame the count may run, as parts of an interval.
constexpr double kLateBy = 0.25;
constexpr double kFarAhead = 1.0;

// How close a spacing must be to a whole number of refreshes to be that number, as a part of it: a limit of 60 on a display really running at 60.06 shouldn't skip a picture now and then.
constexpr double kNearlyWhole = 0.02;

// How much faster than real time motion may run to catch up.
constexpr double kCatchUp = 1.5;

// Further from the clock than this many ticks isn't noise: something stopped, and the clock starts again from here.
constexpr double kLostTicks = 2.0;

// How long before it's due a frame should be ready, how early its drawing may begin, and how much of what's spare comes off that with each frame. Letting go slowly: a frame that's late
// costs far more than one that started a little too early, and the frames that take longest come seconds apart. Measured in Matataki on an RTX 3070: frames take about 3 ms, and up to 9.
constexpr double kSpareWanted = 0.002;
constexpr double kLeastLead = 0.004;
constexpr double kLeastLeadOfStep = 0.75;
constexpr double kSteadyLead = 0.0125;
constexpr double kMostLead = 0.05;
constexpr double kLeadRelax = 0.001;

// Frames late one after another, before that's taken for how things are now.
constexpr int kLateRun = 3;

// A frame this late was held up by something that stopped, not by how long frames take, and it says nothing about when the next should begin, unless this many in a row are. Frames every
// refresh never get that far, since their times move first: being late costs them a refresh, not a picture, and they keep their rate.
constexpr double kStoppedBy = 0.02;
constexpr int    kSlowRun = 8;

} // namespace

void DisplayClock::ForgetTiming() {
    const std::uint64_t missed = missed_;
    *this = DisplayClock{};
    missed_ = missed;
}

void DisplayClock::NoteShown(double at, std::uint64_t frame) {
    const auto found = std::ranges::find_if(waiting_, [&](const Promise &promise) { return frame != 0 && promise.frame == frame; });
    if (found != waiting_.end() && interval_ > 0.0 && !variable_) {
        // Frames behind it in the queue are out by the same.
        const double out_by = std::round((at - found->show) / interval_) * interval_;
        promised_ += out_by;
        for (Promise &promise : waiting_) {
            promise.show += promise.frame > frame ? out_by : 0.0;
        }
    }
    if (count_ == 0) {
        shown_ = last_raw_ = at;
        count_ = 1;
        return;
    }
    const double gap = at - last_raw_;
    last_raw_ = at;
    if (gap <= 0.0) {
        return;
    }
    if (count_ == 1) {
        interval_ = gap;
        shown_ = at;
        count_ = 2;
        return;
    }
    if (unseen_ == 0.0) {
        NoteGap(gap);
    }
    // On a grid, a gap of about two intervals is a refresh missed, not a slower display. Off it, a long gap is a stall, and says nothing about the interval.
    const double refreshes = variable_ ? 1.0 : std::max(1.0, std::round(gap / interval_));
    if (refreshes > 1.0 + unseen_) {
        missed_++;
    }
    refreshes_gone_ += std::max(refreshes - unseen_, 0.0);
    unseen_ = 0.0;
    interval_ += (std::min(gap / refreshes, interval_ * 2.0) - interval_) * kIntervalFollow;
    const double expected = shown_ + interval_ * refreshes;
    shown_ = expected + (at - expected) * kPhaseFollow;
}

// The typical frame says what kind of display this is, because being wrong costs real steadiness and an average would be pulled off by every stall. The shorter gaps show the refresh,
// since a frame can miss one but not beat it. On a grid, most gaps are a whole number of those, even when frames alternate between one refresh and two; with frames shown as they finish,
// they aren't. It's also how the interval gets put right: a first reading, or a window moved to another display, can leave it at a fraction of the truth, where every gap looks whole.
void DisplayClock::NoteGap(double gap) {
    gaps_[gap_count_++ % gaps_.size()] = gap;
    if (gap_count_ < kGapsToMeasure) {
        return;
    }
    std::array<double, 64> sorted = gaps_;
    const std::span        seen(sorted.data(), std::min(gap_count_, sorted.size()));
    const auto             quarter = seen.begin() + static_cast<std::ptrdiff_t>(seen.size() / 4);
    std::ranges::nth_element(seen, quarter);
    const double refresh = *quarter;
    for (double &value : seen) {
        value = std::fabs(value - std::max(1.0, std::round(value / refresh)) * refresh);
    }
    const auto middle = seen.begin() + static_cast<std::ptrdiff_t>(seen.size() / 2);
    std::ranges::nth_element(seen, middle);
    // A change of mind takes many frames, because each one moves when frames are expected.
    votes_ = std::clamp(votes_ + (*middle > std::max(refresh * kVariableFrom, kTimestampNoise) ? 1 : -1), 0, kMostVotes);
    if (votes_ == kMostVotes) {
        variable_ = true;
    } else if (votes_ == 0) {
        variable_ = false;
    }
    if (std::fabs(refresh - interval_) > refresh * kIntervalWrong) {
        interval_ = refresh;
    }
}

double DisplayClock::NextShow(double now, double draw_time, int frames_ahead) const {
    const double ready = now + draw_time;
    if (interval_ <= 0.0 || variable_) {
        return ready + interval_ * (frames_ahead - 1);
    }
    // On a grid each frame lands one refresh after the last. Counting on from there, not working it out from when this frame began, keeps a noisy clock reading from moving a frame
    // by a whole refresh, which would be a jump in motion. The grid itself is only trusted for the phase, and what's really seen puts the count right.
    double next = promised_ + interval_;
    next = shown_ + std::round((next - shown_) / interval_) * interval_;
    if (ready > next + interval_ * kLateBy || next > ready + interval_ * (kFarAhead + frames_ahead)) {
        // It can't make that refresh, or the display has been left behind: the first refresh it can make.
        next = shown_ + std::ceil((ready - shown_) / interval_) * interval_;
    }
    return next;
}

// A frame shows on the refresh after it's handed over, and how long before that it has to be, which depends on the GPU and whatever stands before the display, can't be seen from here and
// moves: aiming a frame at a refresh some way off misses. So every refresh is given a frame, as with no limit at all, and all that's limited is how many of them are new. It goes by the
// refreshes really seen, not the frames, so a picture that takes a while doesn't slow the rate, and a frame never reported still counts, or pictures would stop. A spacing that isn't a whole number of refreshes can only be held on average, and takes turns.
bool DisplayClock::NewPicture(double spacing) {
    double       refreshes = spacing / interval_;
    const double whole = std::round(refreshes);
    if (std::fabs(refreshes - whole) < whole * kNearlyWhole) {
        refreshes = whole;
    }
    if (refreshes <= 1.0) {
        StopHolding();
        return true;
    }
    refreshes_owed_ -= refreshes_gone_;
    refreshes_gone_ = 0.0;
    if (refreshes_owed_ > 0.5) {
        return false;
    }
    refreshes_owed_ = std::max(refreshes_owed_, -refreshes) + refreshes; // after a stop, there's no catching up on what was lost
    return true;
}

double PresentSchedule::Lead() const {
    // Pictures far apart can afford to begin early, and it's what keeps them clear of a frame slower than any seen lately: in Matataki at 60, the lead settling at 9 ms made 3 to 5 late events in
    // 35 s, and 12.5 ms 0 or 1, at the load.
    const double least = std::clamp(step_ * kLeastLeadOfStep, kLeastLead, kSteadyLead);
    return std::min(std::max(lead_, least), MostLead());
}

// A frame can't begin until an image is free, and those ahead of it hold theirs until the frame after them is shown.
double PresentSchedule::MostLead() const {
    return images_ > 1 ? std::min(static_cast<double>(images_ - 1) * std::max(step_, refresh_), kMostLead) : kMostLead;
}

double PresentSchedule::Next(double now, double spacing) {
    double refreshes = std::max(spacing / refresh_, 1.0);
    const double whole = std::round(refreshes);
    if (std::fabs(refreshes - whole) < whole * kNearlyWhole) {
        refreshes = whole;
    }
    step_ = refreshes * refresh_;
    previous_wanted_ = last_wanted_;
    previous_lead_held_ = lead_held_;
    // A frame that has fallen behind gives up its refresh, but one that's only behind a lead risen since the last frame doesn't: that would be a second jump, caused by the
    // first's lesson. Frames begin as soon as they can until they've caught up with it.
    const double lead = lead_held_ > 0.0 ? std::min(Lead(), lead_held_) : Lead();
    const double earliest = now + lead;
    const double wanted = last_wanted_ + step_;
    const bool   behind = wanted < earliest;
    // As far ahead as a full queue of images can be: frames behind it have had their times moved on by that much.
    const bool   far_ahead = wanted > earliest + step_ + refresh_ * static_cast<double>(std::max<std::size_t>(images_, 1));
    if (last_wanted_ > 0.0 && !behind && !far_ahead) {
        gave_up_ = false;
        last_wanted_ = wanted;
        lead_held_ = std::min(Lead(), std::max(lead, wanted - now));
        if (lead < Lead()) {
            // Begun with less than the lead, it can't say the lead should rise again: what it lacks is what the lead has already risen by.
            lead_raised_after_ = std::max(lead_raised_after_, wanted);
        }
        return refresh_seen_ + std::round((wanted - refresh_seen_) / refresh_) * refresh_;
    }
    // It can't make that refresh, or it's the first, or times have run ahead of the display: the first it can make. What was lost isn't caught up, which would only make a second jump.
    gave_up_ = last_wanted_ > 0.0 && behind;
    missed_ += gave_up_ ? 1 : 0;
    lead_held_ = Lead();
    last_wanted_ = refresh_seen_ + std::ceil((now + lead_held_ - refresh_seen_) / refresh_) * refresh_;
    return last_wanted_;
}

void PresentSchedule::TakeBack() {
    last_wanted_ = previous_wanted_;
    lead_held_ = previous_lead_held_;
    missed_ -= gave_up_ ? 1 : 0;
    gave_up_ = false;
}

void PresentSchedule::NoteShown(double target, double shown, double ready) {
    refresh_seen_ = shown;
    // Sent before the times moved, so what happened to it is already known.
    if (target <= 0.0 || target <= moved_after_ + refresh_ * 0.5) {
        return;
    }
    const bool missed = shown - target > refresh_ * 0.5;
    late_run_ = missed ? late_run_ + 1 : 0;
    missed_ += late_run_ == 1 ? 1 : 0;
    // Frames coming every refresh have none to spare, so one that's late leaves those behind it late for good. Frames further apart catch up by themselves, and moving their times as well
    // would only make a second jump, since the next is already on its way. Next puts right anything too far ahead, so a long stop can't turn into a second one.
    if (late_run_ >= kLateRun && step_ < refresh_ * 1.5) {
        moved_after_ = last_wanted_;
        last_wanted_ += std::round((shown - target) / refresh_) * refresh_;
        late_run_ = 0;
    }
    if (ready > 0.0) {
        const double spare = target - ready;
        if (spare >= kSpareWanted) {
            lead_ += (kSpareWanted - spare) * kLeadRelax;
        } else if (target > lead_raised_after_ + refresh_ * 0.5 && (spare > -kStoppedBy || late_run_ >= kSlowRun)) {
            // Once for what's been learnt: the frames on their way were begun before it, and will all say the same.
            lead_ = Lead() + kSpareWanted - spare;
            lead_raised_after_ = last_wanted_;
        }
    } else if (missed && target > lead_raised_after_ + refresh_ * 0.5) {
        lead_ = Lead() + refresh_;
        lead_raised_after_ = last_wanted_;
    }
    lead_ = std::clamp(lead_, kLeastLead, std::max(kLeastLead, MostLead()));
}

void DisplayClock::NoteDrawn(double show, std::uint64_t frame) {
    promised_ = show;
    waiting_[frame % waiting_.size()] = {frame, show};
}

void TickClock::NoteTick(double at) {
    if (arrived_ == 0) {
        latest_ = last_raw_ = at;
        arrived_ = 1;
        return;
    }
    gaps_[(arrived_ - 1) % gaps_.size()] = at - last_raw_;
    last_raw_ = at;
    arrived_++;
    // A game behind its clock ticks more slowly, so the length is measured. An average, for ticks of uneven lengths, leaving out only what's far from typical, since a load is one gap of seconds.
    if (arrived_ > gaps_.size()) {
        std::array<double, 32> sorted = gaps_;
        const auto             middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
        std::ranges::nth_element(sorted, middle);
        const double typical = *middle;
        double       sum = 0.0;
        std::size_t  counted = 0;
        for (const double gap : gaps_) {
            if (gap <= typical * kLoadGap) {
                sum += gap;
                counted++;
            }
        }
        tick_length_ = std::clamp(sum / static_cast<double>(counted), declared_length_ / kTickLengthRange, declared_length_ * kTickLengthRange);
    }
    const double expected = latest_ + tick_length_;
    const double error = at - expected;
    latest_ = std::fabs(error) > kLostTicks * tick_length_ ? at : expected + error * kAnchorFollow;
}

double TickClock::Wanted(double show, double lead) const {
    // Only ticks that have arrived by the time a frame is drawn can be in it.
    return (show - lead - latest_) / tick_length_ + static_cast<double>(arrived_) - 2.0 - cushion_;
}

bool TickClock::WantsNextTick(double show, double lead) const {
    return played_ == 0 || Wanted(show, lead) > static_cast<double>(played_) - 1.0;
}

TickMoment TickClock::MomentAt(double show, double lead) {
    if (played_ == 0) {
        return {};
    }
    const double newest = static_cast<double>(played_) - 1.0;
    const double wanted = Wanted(show, lead);
    if (!placed_ || wanted - position_ > kLostTicks) {
        position_ = std::max(wanted, newest - 1.0);
        placed_ = true;
    } else {
        // Behind, after a late tick, motion catches up a little fast rather than leaping.
        const double limit = position_ + std::max(show - last_show_, 0.0) / tick_length_ * kCatchUp;
        position_ = std::max(position_, std::min(wanted, limit));
    }
    last_show_ = show;
    TickMoment out;
    out.held = wanted > newest && played_ == arrived_;
    if (out.held) {
        held_++;
    }
    position_ = std::min(position_, newest);
    out.moment = static_cast<float>(std::clamp(position_ - (newest - 1.0), 0.0, 1.0));
    return out;
}

} // namespace noktus
