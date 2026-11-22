#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <utility>
#include <vector>

#include "pacing.hpp"

// The clocks against a simulated display and game, including what a real one rarely does on demand.
namespace {

constexpr double kTick = 1.0 / 60.0;

int g_failures = 0;

void Check(const char *what, bool passed, double value = 0.0) {
    std::printf("%s %s (%.5f)\n", passed ? "ok    " : "FAILED", what, value);
    g_failures += passed ? 0 : 1;
}

// A game and a display running together. Ticks are due on the tick grid, plus whatever the test adds; the display shows a frame each refresh.
struct Run {
    double refresh = 1.0 / 60.0;
    double duration = 4.0;
    double tick_noise = 0.0;    // how late a tick can arrive, at random
    double shown_noise = 0.0;   // how late a reading of the display can be
    double late_at = -1.0;      // a tick around this time is this late
    double late_by = 0.0;
    double draw_noise = 0.0;    // variable refresh: a frame is seen when it's done, after refresh plus up to this
    double cushion = 0.1;
    double tick = kTick;        // how long ticks really take, whatever the clock was told

    std::vector<double> positions; // in ticks, frame by frame
    std::vector<double> times;     // when each frame was really seen
    std::uint64_t       held = 0;
    std::uint64_t       held_early = 0; // of those, in the first 250 frames
    double              estimate = 0.0;
    bool                variable = false;
    bool                ever_variable = false;

    void Go() {
        std::mt19937                           random(12345);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        noktus::DisplayClock                   display;
        noktus::TickClock                      ticks;
        ticks.SetTickLength(kTick);
        ticks.SetCushion(cushion);
        double next_tick = 0.0;
        double vblank = 0.0;
        double arrived = 0;
        double played = 0;
        while (vblank < duration) {
            // Everything that's arrived by the time this frame begins.
            while (next_tick <= vblank) {
                double at = next_tick + unit(random) * tick_noise;
                if (late_at >= 0.0 && next_tick >= late_at && next_tick < late_at + tick) {
                    at += late_by;
                }
                if (at > vblank) {
                    break;
                }
                ticks.NoteTick(at);
                arrived++;
                next_tick += tick;
            }
            const double show = display.NextShow(vblank, draw_noise > 0.0 ? refresh + draw_noise / 2.0 : 0.001);
            display.NoteDrawn(show, static_cast<std::uint64_t>(positions.size() + 1));
            const double interval = display.Interval();
            while (played < arrived && ticks.WantsNextTick(show, interval)) {
                ticks.NotePlayed();
                played++;
            }
            const noktus::TickMoment moment = ticks.MomentAt(show, interval);
            positions.push_back(played - 2.0 + static_cast<double>(moment.moment));
            if (positions.size() == 250) {
                held_early = ticks.Held();
            }
            vblank += refresh + unit(random) * draw_noise;
            times.push_back(vblank);
            display.NoteShown(vblank + unit(random) * shown_noise, static_cast<std::uint64_t>(positions.size()));
            ever_variable = ever_variable || display.Variable();
        }
        held = ticks.Held();
        estimate = display.Interval();
        variable = display.Variable();
    }

// Skips the start, where the clocks are finding their feet.
    std::vector<double> Steps(std::size_t from = 60) const {
        std::vector<double> steps;
        for (std::size_t i = from; i + 1 < positions.size(); i++) {
            steps.push_back(positions[i + 1] - positions[i]);
        }
        return steps;
    }
};

double Spread(const std::vector<double> &values) {
    const auto [low, high] = std::ranges::minmax_element(values);
    return *high - *low;
}

bool NeverBack(const Run &run) {
    return std::ranges::all_of(run.Steps(1), [](double step) { return step >= -1e-6; });
}

// Frames coming fast and then at refreshes, as when V-Sync goes back on: judged by the fast ones, every refresh would look like several missed.
void ForgettingTimingKeepsTheNewWayFromLookingLate() {
    noktus::DisplayClock clock;
    double               at = 1.0;
    for (int i = 0; i < 200; i++) {
        clock.NoteShown(at += 0.001);
    }
    const std::uint64_t missed = clock.Missed();
    clock.ForgetTiming();
    Check("what's been counted stays counted", clock.Missed() == missed && clock.Interval() == 0.0, clock.Interval());
    for (int i = 0; i < 100; i++) {
        clock.NoteShown(at += kTick);
    }
    Check("and the new way isn't taken for missed refreshes", clock.Missed() - missed <= 1, static_cast<double>(clock.Missed() - missed));
}

// How many refreshes each new picture stays up for, with a frame given to every refresh of a display running a little off its stated rate, as real ones do.
std::vector<int> PictureLengths(double refresh, double limit, int refreshes, int lost_to_each_picture = 0) {
    noktus::DisplayClock clock;
    double               at = 1.0;
    std::vector<int>     lengths;
    int                  since = 0;
    int                  lost = 0;
    for (int i = 0; i < refreshes; i++) {
        clock.NoteShown(at += refresh * (1 + lost));
        since += 1 + lost;
        lost = 0;
        if (clock.Measured() && clock.NewPicture(1.0 / limit)) {
            lengths.push_back(since);
            since = 0;
            lost = lost_to_each_picture;
        }
    }
    lengths.erase(lengths.begin(), lengths.begin() + 3); // the refreshes before it was measured count against the first
    return lengths;
}

void LimitsCountRefreshes() {
    for (const auto [limit, refreshes] : {std::pair{60.0, 4}, {120.0, 2}, {30.0, 8}, {20.0, 12}}) {
        const std::vector<int> lengths = PictureLengths(1.0 / 239.96, limit, 20000);
        Check("a limit that divides the refresh gives every picture the same time", std::ranges::all_of(lengths, [&](int length) { return length == refreshes; }), limit);
    }
    {
        const std::vector<int> lengths = PictureLengths(1.0 / 240.0, 144.0, 20000);
        double                 total = 0.0;
        for (const int length : lengths) {
            total += length;
        }
        Check("one that doesn't holds on average", std::fabs(static_cast<double>(lengths.size()) * 240.0 / total - 144.0) < 0.1, total);
        Check("taking turns between the two nearest", std::ranges::all_of(lengths, [](int length) { return length == 1 || length == 2; }));
    }
    Check("a limit just below the refresh shows every frame new", std::ranges::all_of(PictureLengths(1.0 / 60.06, 60.0, 2000), [](int length) { return length == 1; }));
    {
        // A heavy picture holds the next frame up, and the refreshes it costs are part of its time.
        const std::vector<int> lengths = PictureLengths(1.0 / 239.96, 60.0, 20000, 1);
        Check("a picture that costs a refresh doesn't slow the rate", std::ranges::all_of(lengths, [](int length) { return length == 4; }), static_cast<double>(lengths.size()));
    }
    Check("as does one above it", std::ranges::all_of(PictureLengths(1.0 / 240.0, 300.0, 2000), [](int length) { return length == 1; }));
    {
        // Every frame's report can go missing, when ticks and frames keep the same time: pictures can't stop for it.
        noktus::DisplayClock clock;
        double               at = 1.0;
        for (int i = 0; i < 100; i++) {
            clock.NoteShown(at += 1.0 / 240.0);
        }
        int pictures = 0;
        for (int i = 0; i < 2000; i++) {
            pictures += clock.NewPicture(1.0 / 60.0) ? 1 : 0;
            clock.NoteUnseen();
        }
        Check("frames never reported still count", pictures >= 499 && pictures <= 501, pictures);
        // Half reported: the gap to each one seen covers the one before, which mustn't count again.
        pictures = 0;
        for (int i = 0; i < 2000; i += 2) {
            pictures += clock.NewPicture(1.0 / 60.0) ? 1 : 0;
            clock.NoteUnseen();
            pictures += clock.NewPicture(1.0 / 60.0) ? 1 : 0;
            clock.NoteShown(at += 2.0 / 240.0);
        }
        Check("and aren't counted twice", pictures >= 499 && pictures <= 501, pictures);
        Check("nor do gaps across them change the refresh", std::fabs(clock.Interval() - 1.0 / 240.0) < 0.0002, clock.Interval() * 1000.0);
        pictures = 0;
        for (int i = 0; i < 2000; i += 2) {
            pictures += clock.NewPicture(1.0 / 120.0) ? 1 : 0;
            clock.NoteUnseen();
            pictures += clock.NewPicture(1.0 / 120.0) ? 1 : 0;
            clock.NoteShown(at += 2.0 / 240.0);
        }
        Check("so a limit near the refresh holds with half unreported", pictures >= 999 && pictures <= 1001, pictures);
    }
    {
        // A first reading far too short: every later gap looks like a whole number of them.
        noktus::DisplayClock clock;
        double               at = 1.0;
        clock.NoteShown(at);
        clock.NoteShown(at += 0.001);
        for (int i = 0; i < 40 && !clock.Measured(); i++) {
            clock.NoteShown(at += 1.0 / 240.0);
        }
        Check("a bad first reading is put right before a limit goes by it", clock.Measured() && std::fabs(clock.Interval() - 1.0 / 240.0) < 0.0003, clock.Interval() * 1000.0);
    }
    {
        // The refresh goes on being measured, since every refresh has a frame.
        noktus::DisplayClock clock;
        double               at = 1.0;
        for (int i = 0; i < 500; i++) {
            clock.NoteShown(at += 1.0 / 240.0);
        }
        for (int i = 0; i < 500; i++) {
            clock.NoteShown(at += 1.0 / 100.0);
        }
        Check("a window moved to a slower display is followed", std::fabs(clock.Interval() - 0.01) < 0.0005, clock.Interval() * 1000.0);
    }
}

} // namespace

// Frames aimed at a display that shows each on the refresh asked for, or the first it can make if the frame wasn't ready.
struct Scheduled {
    double              refresh = 1.0 / 240.0;
    double              spacing = 1.0 / 60.0;
    double              draw = 0.001;        // how long a frame takes to be ready, from its start
    double              slow_at = -1.0;      // a frame begun around this time takes this long
    double              slow_draw = 0.0;
    double              duration = 4.0;
    double              stop_at = -1.0;      // the display shows nothing from here
    double              stop_for = 0.0;
    double              slow_for = 0.01;     // how long around slow_at frames are slow
    noktus::PresentSchedule schedule;
    std::size_t         reported_after = 3; // frames sent before one's report comes back
    std::vector<double> shown;
    std::vector<double> targets;

    void Go() {
        double now = 1.0;
        schedule.SetRefresh(refresh);
        schedule.NoteShown(0.0, now, 0.0);
        std::vector<double> readies;
        std::size_t         reported = 0;
        while (now < 1.0 + duration) {
            const double target = schedule.Next(now, spacing);
            const double start = std::max(now, target - schedule.Lead());
            const double ready = start + (slow_at >= 0.0 && std::fabs(start - slow_at) < slow_for ? slow_draw : draw);
            // One frame a refresh at most, as a real queue, so a late one pushes back those behind it.
            double seen = target + std::max(0.0, std::ceil((ready - target) / refresh)) * refresh;
            seen = shown.empty() ? seen : std::max(seen, shown.back() + refresh);
            if (stop_at >= 0.0 && seen >= stop_at && seen < stop_at + stop_for) {
                seen = std::ceil((stop_at + stop_for) / refresh) * refresh;
                seen = std::max(seen, shown.back() + refresh);
            }
            shown.push_back(seen);
            targets.push_back(target);
            readies.push_back(ready);
            while (reported + reported_after < shown.size()) {
                schedule.NoteShown(targets[reported], shown[reported], readies[reported]);
                reported++;
            }
            now = ready;
        }
    }

    double LargestGapAfter(double time) const {
        double largest = 0.0;
        for (std::size_t i = 1; i < shown.size(); i++) {
            largest = shown[i - 1] >= time ? std::max(largest, shown[i] - shown[i - 1]) : largest;
        }
        return largest;
    }

    std::vector<int> Gaps() const {
        std::vector<int> gaps;
        for (std::size_t i = 1; i < shown.size(); i++) {
            gaps.push_back(static_cast<int>(std::lround((shown[i] - shown[i - 1]) / refresh)));
        }
        return gaps;
    }
};

void TargetsHoldTheRate() {
    {
        Scheduled run;
        run.Go();
        const auto gaps = run.Gaps();
        Check("targets: 60 on 240 is always four refreshes", std::ranges::all_of(gaps, [](int gap) { return gap == 4; }), static_cast<double>(gaps.size()));
        Check("and none are missed", run.schedule.Missed() == 0, static_cast<double>(run.schedule.Missed()));
        Check("and begins with time in hand, however fast frames have been", std::fabs(run.schedule.Lead() - 0.0125) < 1e-6, run.schedule.Lead());
    }
    {
        Scheduled run;
        run.refresh = 1.0 / 239.9;
        run.Go();
        const auto gaps = run.Gaps();
        Check("targets: a display a little off doesn't skip a picture now and then", std::ranges::all_of(gaps, [](int gap) { return gap == 4; }), run.refresh);
    }
    {
        Scheduled run;
        run.spacing = 0.0;
        run.Go();
        const auto gaps = run.Gaps();
        Check("targets: no limit is every refresh", std::ranges::all_of(gaps, [](int gap) { return gap == 1; }), static_cast<double>(gaps.size()));
        Check("and lets go of what it doesn't need", run.schedule.Lead() < 0.0105, run.schedule.Lead());
    }
    {
        Scheduled run;
        run.spacing = 0.0;
        run.slow_at = 3.0;
        run.slow_draw = 0.015;
        run.Go();
        const double behind = run.shown.back() - run.targets.back();
        Check("targets: frames every refresh don't stay behind after a late one", std::fabs(behind) < run.refresh * 0.5, behind);
        Check("and that's counted, but not for every frame behind it", run.schedule.Missed() > 0 && run.schedule.Missed() < 8, static_cast<double>(run.schedule.Missed()));
    }
    {
        Scheduled run;
        run.spacing = 1.0 / 100.0;
        run.Go();
        const auto gaps = run.Gaps();
        double     mean = 0.0;
        for (const int gap : gaps) {
            mean += gap;
        }
        mean /= static_cast<double>(gaps.size());
        Check("targets: a spacing between refreshes averages out", std::fabs(mean - 2.4) < 0.01, mean);
        Check("using only the refreshes either side", std::ranges::all_of(gaps, [](int gap) { return gap == 2 || gap == 3; }), mean);
    }
    {
        Scheduled run;
        run.draw = 0.01;
        run.Go();
        const auto gaps = run.Gaps();
        std::size_t off = 0;
        for (std::size_t i = gaps.size() / 2; i < gaps.size(); i++) {
            off += gaps[i] != 4 ? 1 : 0;
        }
        Check("targets: slow frames begin earlier and settle", off == 0 && run.schedule.Lead() > 0.01, run.schedule.Lead());
    }
    {
        Scheduled run;
        run.slow_at = 3.0;
        run.slow_draw = 0.03;
        run.Go();
        const auto gaps = run.Gaps();
        std::size_t off = 0;
        for (const int gap : gaps) {
            off += gap != 4 ? 1 : 0;
        }
        Check("targets: one slow frame costs a few frames, then the rate is back", off > 0 && off < 6, static_cast<double>(off));
        Check("and its lateness is counted", run.schedule.Missed() > 0 && run.schedule.Missed() < 6, static_cast<double>(run.schedule.Missed()));
        const auto tail = std::vector<int>(gaps.end() - 60, gaps.end());
        Check("and stays on the refreshes", std::ranges::all_of(tail, [](int gap) { return gap == 4; }), 0.0);
    }
    for (const std::size_t images : {4u, 5u, 8u}) {
        Scheduled run;
        run.spacing = 0.0;
        run.draw = 0.002;
        run.stop_at = 3.0;
        run.stop_for = 0.01;
        run.schedule.SetImages(images);
        run.Go();
        const double behind = run.shown.back() - run.targets.back();
        Check("targets: frames every refresh get back on time after a short stop", std::fabs(behind) < run.refresh * 0.5, behind);
    }
    for (const double spacing : {0.0, 1.0 / 60.0}) {
        Scheduled run;
        run.spacing = spacing;
        run.stop_at = 3.0;
        run.stop_for = 1.0;
        run.duration = 6.0;
        run.Go();
        Check("targets: a stop in the display isn't followed by another", run.LargestGapAfter(4.05) < 0.05, run.LargestGapAfter(4.05));
    }
    {
        Scheduled run;
        run.spacing = 0.0;
        run.slow_at = 3.0;
        run.slow_for = 0.1;
        run.slow_draw = 0.02;
        run.schedule.SetImages(4);
        run.Go();
        Check("targets: a slow patch can't push the lead past what the images allow", run.schedule.Lead() <= 3 * run.refresh + 1e-9, run.schedule.Lead());
        const auto gaps = run.Gaps();
        const auto tail = std::vector<int>(gaps.end() - 120, gaps.end());
        Check("and frames are back at every refresh", std::ranges::all_of(tail, [](int gap) { return gap == 1; }), 0.0);
    }
    {
        Scheduled run;
        run.slow_at = 2.0;
        run.slow_for = 0.15;
        run.slow_draw = 0.1;
        const double before = run.schedule.Lead();
        run.Go();
        Check("targets: a burst like a load doesn't leave frames starting early", run.schedule.Lead() <= before + 0.002, run.schedule.Lead());
    }
    {
        noktus::PresentSchedule schedule;
        schedule.SetRefresh(1.0 / 240.0);
        schedule.NoteShown(0.0, 1.0, 0.0);
        const double first = schedule.Next(1.0, 1.0 / 60.0);
        schedule.Next(1.1, 1.0 / 60.0);
        schedule.Forget();
        schedule.TakeBack();
        schedule.SetRefresh(1.0 / 240.0);
        schedule.NoteShown(0.0, 2.0, 0.0);
        const double after = schedule.Next(2.0, 1.0 / 60.0);
        Check("targets: nothing comes back from before a new swapchain", after > first && schedule.Missed() <= 1, static_cast<double>(schedule.Missed()));
    }
    {
        Scheduled run;
        run.slow_at = 2.0;
        run.slow_for = 2.0;
        run.slow_draw = 0.04;
        run.Go();
        Check("targets: frames that stay slow are learnt from, however slow", run.schedule.Lead() > 0.03, run.schedule.Lead());
    }
    {
        noktus::PresentSchedule schedule;
        schedule.SetRefresh(1.0 / 240.0);
        schedule.NoteShown(0.0, 1.0, 0.0);
        const double first = schedule.Next(1.0, 1.0 / 30.0);
        const double second = schedule.Next(1.0, 1.0 / 30.0);
        schedule.TakeBack();
        const double again = schedule.Next(1.0, 1.0 / 30.0);
        Check("targets: a frame never sent doesn't cost a picture", second > first && again == second, again - first);
        schedule.Forget();
        Check("targets: a new swapchain has to be heard from again", !schedule.Ready(), 0.0);
    }
    {
        // A frame reported short of time teaches a longer lead. The frame begun next was held to the old one and is on time by it: it begins at once
        // rather than giving up its refresh as well, which would be a second jump for one late frame, and the lead reaches frames as they catch up.
        noktus::PresentSchedule schedule;
        const double            refresh = 1.0 / 240.0;
        schedule.SetRefresh(refresh);
        schedule.SetImages(4);
        schedule.NoteShown(0.0, 1.0, 0.0);
        double now = 1.0;
        double target = 0.0;
        for (int frame = 0; frame < 2000; frame++) {
            target = schedule.Next(now, 0.0);
            schedule.NoteShown(target, target, target - 0.01);
            now = target - schedule.Lead() + 0.001;
        }
        const double relaxed = schedule.Lead();
        const std::uint64_t missed = schedule.Missed();
        target = schedule.Next(now, 0.0);
        schedule.NoteShown(target, target, target + 0.002);
        const double risen = schedule.Lead();
        schedule.Next(target - relaxed - 0.002, 0.0); // begun with time in hand, it's held to the risen lead
        schedule.TakeBack(); // but never sent: the one after it is held to what the last one sent was
        const double next = schedule.Next(target - relaxed + 0.0005, 0.0);
        const double after = schedule.Next(target - relaxed + 0.0015, 0.0);
        Check("targets: a lead that rises after it relaxed", relaxed < 0.01 && risen > relaxed + 0.003, risen - relaxed);
        Check("doesn't cost the frame begun next its refresh", std::fabs(next - target - refresh) < 1e-6 && schedule.Missed() == missed, next - target);
        Check("nor those behind it", std::fabs(after - target - 2.0 * refresh) < 1e-6 && schedule.Missed() == missed, after - target);
    }
    {
        Scheduled run;
        run.slow_at = 3.0;
        run.slow_draw = 0.5;
        const double before = run.schedule.Lead();
        run.Go();
        Check("targets: a stop says nothing about how long frames take", run.schedule.Lead() <= before, run.schedule.Lead());
    }
}

int main() {
    TargetsHoldTheRate();
    ForgettingTimingKeepsTheNewWayFromLookingLate();
    LimitsCountRefreshes();
    {
        Run run;
        run.Go();
        const auto steps = run.Steps();
        Check("60 ticks on 60 Hz: every frame moves by one tick", Spread(steps) < 0.02, Spread(steps));
        Check("and nothing is held", run.held < 5, static_cast<double>(run.held));
    }
    {
        Run run;
        run.refresh = 1.0 / 240.0;
        run.Go();
        const auto steps = run.Steps(240);
        Check("240 Hz: even quarter steps", Spread(steps) < 0.02, Spread(steps));
        Check("240 Hz: the interval is found", std::fabs(run.estimate - run.refresh) < 1e-5, run.estimate);
    }
    {
        // The case behind the owner's stutter: 144 Hz doesn't divide evenly into 60 ticks, so sampling has to come from time, not frame counts.
        Run run;
        run.refresh = 1.0 / 144.0;
        run.Go();
        const auto steps = run.Steps(144);
        Check("144 Hz: even steps though ticks don't divide it", Spread(steps) < 0.02, Spread(steps));
    }
    {
        Run run;
        run.refresh = 1.0 / 240.0;
        run.tick_noise = 0.002;
        run.shown_noise = 0.0005;
        run.Go();
        const auto steps = run.Steps(480);
        Check("noisy ticks and readings: steps stay even", Spread(steps) < 0.12, Spread(steps));
        Check("timestamp noise on a fast display isn't variable refresh, at any point", !run.ever_variable, 0.0);
        Check("never backwards", NeverBack(run));
        Check("rarely held", static_cast<double>(run.held) / static_cast<double>(run.positions.size()) < 0.01, static_cast<double>(run.held));
    }
    {
        Run run;
        run.refresh = 1.0 / 144.0;
        run.late_at = 2.0;
        run.late_by = 0.012;
        run.Go();
        Check("a late tick: never backwards", NeverBack(run));
        Check("a late tick: holds a little", run.held > 0, static_cast<double>(run.held));
        double worst = 0;
        for (const double step : run.Steps(144)) {
            worst = std::max(worst, step);
        }
        Check("a late tick: no leap afterwards", worst < 0.7, worst);
    }
    {
        // Variable refresh: frames arrive unevenly, and motion follows the time each is really seen, to within the unevenness itself.
        Run run;
        run.refresh = 1.0 / 144.0;
        run.draw_noise = 0.006;
        run.Go();
        std::vector<double> lag;
        for (std::size_t i = 300; i < run.positions.size(); i++) { // once it's been noticed
            lag.push_back(run.times[i] / kTick - run.positions[i]);
        }
        Check("variable refresh is noticed", run.variable, 0.0);
        Check("variable refresh: never backwards", NeverBack(run));
        Check("variable refresh: motion keeps to real time", Spread(lag) < 0.5, Spread(lag)); // frames themselves stray by 0.36 of a tick, and the interval's smoothing adds to it
        // Counted once it's been noticed: until then frames are expected on a grid they don't keep.
        Check("variable refresh: once noticed, nothing stalls", run.held - run.held_early < 5, static_cast<double>(run.held - run.held_early));
    }
    for (const double rate : {59.94, 55.0, 50.0, 45.0, 30.0, 70.0}) {
        // A game behind its clock ticks more slowly than it says. Motion has to stay even, at whatever rate ticks really come.
        Run run;
        run.refresh = 1.0 / 240.0;
        run.tick = 1.0 / rate;
        run.tick_noise = 0.0005;
        run.Go();
        const auto  steps = run.Steps(480); // once enough ticks have come to measure them, which at 30 a second takes over a second
        std::size_t frozen = 0;
        for (const double step : steps) {
            frozen += step < 1e-6 ? 1 : 0;
        }
        const double share = static_cast<double>(frozen) / static_cast<double>(steps.size());
        std::printf("at %.2f ticks a second: ", rate);
        Check("hardly a frame stands still", share < 0.03, share);
        double worst = 0;
        for (const double step : steps) {
            worst = std::max(worst, step);
        }
        std::printf("at %.2f ticks a second: ", rate);
        Check("and none leaps", worst < 0.45, worst);
    }
    {
        // Frames that take one refresh and then two aren't a variable display. That's the GPU-bound case, and it has to stay on the grid.
        noktus::DisplayClock display;
        double               at = 0.0;
        bool                 ever = false;
        for (int i = 0; i < 2000; i++) {
            at += (i % 2 == 0 ? 1.0 : 2.0) / 240.0;
            display.NoteShown(at);
            ever = ever || display.Variable();
        }
        Check("alternating one and two refreshes stays on the grid", !ever);
        Check("and the refresh is found", std::fabs(display.Interval() - 1.0 / 240.0) < 1e-4, display.Interval());
        Check("and the misses counted", display.Missed() > 900, static_cast<double>(display.Missed()));
    }
    {
        // A first reading much too short, as when frames run free until the swapchain fills.
        noktus::DisplayClock display;
        double               at = 0.0;
        display.NoteShown(at);
        display.NoteShown(at += 0.0015);
        for (int i = 0; i < 400; i++) {
            display.NoteShown(at += 1.0 / 60.0);
        }
        Check("a wrong first reading is put right", std::fabs(display.Interval() - 1.0 / 60.0) < 1e-4, display.Interval());
    }
    {
        // A window moved to a slower display.
        noktus::DisplayClock display;
        double               at = 0.0;
        for (int i = 0; i < 400; i++) {
            display.NoteShown(at += 1.0 / 240.0);
        }
        for (int i = 0; i < 200; i++) {
            display.NoteShown(at += 1.0 / 60.0);
        }
        Check("a slower display is found", std::fabs(display.Interval() - 1.0 / 60.0) < 1e-4, display.Interval());
    }
    {
        // A stall on a variable display says nothing about its interval.
        std::mt19937                           random(3);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        noktus::DisplayClock                   display;
        double                                 at = 0.0;
        for (int i = 0; i < 400; i++) {
            display.NoteShown(at += 0.007 + unit(random) * 0.006);
        }
        const double before = display.Interval();
        Check("variable before the stall", display.Variable());
        display.NoteShown(at += 1.0);
        Check("a stall barely moves the interval", display.Interval() < before * 1.1, display.Interval());
    }
    {
        // What's promised has to be what's seen: a frame a refresh out stands a refresh away from its moment. Frames queue on a display that shows one each refresh.
        // skip: a frame at 300 is never drawn. lose: one is drawn and never reported, as when a wait gives up. Frames are reported as the renderer does, each once and by number.
        const auto check = [](double draw, bool skip, bool lose, int ahead_from, int ahead_until, const char *what) {
            constexpr double kRefresh = 1.0 / 60.0;
            struct Queued {
                std::uint64_t frame;
                double        show;
            };
            noktus::DisplayClock display;
            std::vector<Queued>  queue;
            double               worst = 0.0;
            double               now = 0.0;
            std::uint64_t        frame = 0;
            for (int i = 0; i < 900; i++) {
                const int    ahead = i >= ahead_from && i < ahead_until ? 2 : 1;
                const double show = display.NextShow(now, draw, ahead);
                if (!(skip && i == 300)) {
                    frame++;
                    display.NoteDrawn(show, frame);
                    queue.push_back({frame, show});
                }
                while (queue.size() >= static_cast<std::size_t>(ahead)) {
                    now += kRefresh;
                    const Queued shown = queue.front();
                    queue.erase(queue.begin());
                    if (!(lose && i == 300)) {
                        display.NoteShown(now, shown.frame);
                    }
                    if (i > 100 && std::abs(i - ahead_from) > 3 && std::abs(i - ahead_until) > 3 && !(lose && std::abs(i - 300) < 3)) {
                        worst = std::max(worst, std::fabs(shown.show - now));
                    }
                }
            }
            Check(what, worst < kRefresh * 0.5, worst);
        };
        check(0.001, false, false, 100000, 100000, "cheap frames are promised the refresh they get");
        check(0.0067, false, false, 100000, 100000, "dearer frames too");
        check(0.0067, true, false, 100000, 100000, "a frame not drawn uses up no refresh");
        check(0.0067, false, true, 100000, 100000, "a frame never reported shifts nothing after it");
        check(0.0067, false, false, 200, 100000, "after moving to two ahead");
        check(0.012, false, false, 200, 500, "and back to one");
    }
    {
        // Ticks of one and two refreshes, as a game held to the display gets: the length is their average.
        noktus::TickClock ticks;
        ticks.SetTickLength(kTick);
        double at = 1.0;
        for (int i = 0; i < 400; i++) {
            ticks.NoteTick(at);
            ticks.NotePlayed();
            at += (i % 10 < 7 ? 1.0 : 2.0) * kTick;
        }
        Check("uneven ticks: the length is their average", std::fabs(ticks.TickLength() - 1.3 * kTick) < 0.15 * kTick, ticks.TickLength());
    }
    {
        // A few long ticks count, or the clock falls behind. A load doesn't.
        noktus::TickClock ticks;
        ticks.SetTickLength(kTick);
        double at = 1.0;
        for (int i = 0; i < 400; i++) {
            ticks.NoteTick(at);
            ticks.NotePlayed();
            at += (i % 16 == 0 ? 2.0 : 1.0) * kTick;
        }
        Check("one long tick in 16 counts", std::fabs(ticks.TickLength() - kTick * 17.0 / 16.0) < 0.03 * kTick, ticks.TickLength());
        at += 5.0;
        ticks.NoteTick(at);
        Check("a load doesn't", ticks.TickLength() < 1.2 * kTick, ticks.TickLength());
    }
    {
        // A frame begins when the last is seen, and a reading of the clock wanders: by about 0.1 ms on the owner's display, and five times that here. Promises mustn't wander with it.
        std::mt19937                           random(7);
        std::uniform_real_distribution<double> unit(0.0, 1.0);
        noktus::DisplayClock                   display;
        constexpr double                       kRefresh = 1.0 / 240.0;
        std::vector<double>                    steps;
        double                                 last = 0.0;
        for (int i = 0; i < 2000; i++) {
            const double vblank = i * kRefresh;
            const double reading = vblank + unit(random) * 0.0005;
            display.NoteShown(reading, static_cast<std::uint64_t>(i));
            const double show = display.NextShow(reading, 0.003, 2);
            display.NoteDrawn(show, static_cast<std::uint64_t>(i + 2));
            if (i > 200) {
                steps.push_back(show - last);
            }
            last = show;
        }
        Check("noisy readings: frames still a refresh apart", Spread(steps) < kRefresh * 0.2, Spread(steps));
    }
    {
        noktus::DisplayClock display;
        for (int i = 0; i < 40; i++) {
            display.NoteShown(i * 0.01);
        }
        Check("a steady display keeps a grid", !display.Variable());
        noktus::DisplayClock stalling;
        for (int i = 0; i < 400; i++) {
            stalling.NoteShown(i * 0.004 + (i % 9 == 0 ? 0.004 : 0.0) + (i % 37 == 0 ? 0.002 : 0.0));
        }
        Check("nor do stalls on a fixed display make it variable", !stalling.Variable());
        display.NoteShown(0.41); // one refresh skipped
        Check("a missed refresh is counted", display.Missed() == 1, static_cast<double>(display.Missed()));
        Check("and doesn't move the interval", std::fabs(display.Interval() - 0.01) < 1e-4, display.Interval());
        const double next = display.NextShow(0.4105, 0.001);
        Check("the next show is the next refresh", std::fabs(next - 0.42) < 2e-3, next);
        const double busy = display.NextShow(0.4205, 0.015);
        Check("a long frame makes a later one", busy > next + 0.015, busy);
    }
    {
        noktus::TickClock ticks;
        ticks.SetTickLength(kTick);
        Check("before any tick, nothing to do", ticks.MomentAt(0.0, kTick).moment == 1.0f);
        Check("the first tick is wanted at once", ticks.WantsNextTick(0.0, kTick));
        ticks.NoteTick(1.0);
        ticks.NotePlayed();
        ticks.NoteTick(1.0 + kTick);
        Check("a tick arrived too early for its moment waits", !ticks.WantsNextTick(1.0 + kTick, kTick));
        Check("and is wanted once frames reach it", ticks.WantsNextTick(1.0 + 3.5 * kTick, kTick));
        ticks.NotePlayed();
        // A load: ticks stop for seconds. It holds, and picks up again afterwards.
        Check("a long gap holds", ticks.MomentAt(5.0, kTick).held);
        double at = 9.0;
        for (int i = 0; i < 10; i++, at += kTick) {
            ticks.NoteTick(at);
            ticks.NotePlayed();
        }
        const noktus::TickMoment after = ticks.MomentAt(at - kTick, kTick);
        Check("after a stall it picks up", !after.held, after.moment);
    }
    {
        // More cushion means the same frame needs an older tick.
        noktus::TickClock near;
        noktus::TickClock far;
        near.SetTickLength(kTick);
        far.SetTickLength(kTick);
        near.SetCushion(0.0);
        far.SetCushion(0.5);
        near.NoteTick(1.0);
        far.NoteTick(1.0);
        near.NotePlayed();
        far.NotePlayed();
        const double show = 1.0 + 2.3 * kTick;
        Check("more cushion stands further back", near.WantsNextTick(show, kTick) && !far.WantsNextTick(show, kTick));
    }
    {
        // A tick this late fits inside a larger cushion, and nothing is held at all.
        Run steady;
        steady.refresh = 1.0 / 144.0;
        steady.late_at = 2.0;
        steady.late_by = 0.006;
        steady.cushion = 0.5;
        steady.Go();
        Check("a cushion absorbs a late tick", steady.held == 0, static_cast<double>(steady.held));
    }
    std::puts(g_failures == 0 ? "pacing: passed" : "pacing: FAILED");
    return g_failures == 0 ? 0 : 1;
}
