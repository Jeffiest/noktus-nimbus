#include <atomic>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

#include "workers.hpp"

// Sharing out work: everything done once, whatever the threads, and failures reaching the caller.
namespace {

int g_failures = 0;

void Check(const char *what, bool passed) {
    std::printf("%s %s\n", passed ? "ok    " : "FAILED", what);
    g_failures += passed ? 0 : 1;
}

void Shares(int threads) {
    noktus::Workers workers(threads);
    bool            all_once = true;
    for (const std::size_t count : {std::size_t{0}, std::size_t{1}, std::size_t{15}, std::size_t{16}, std::size_t{17}, std::size_t{1000}, std::size_t{100000}}) {
        std::vector<std::atomic<int>> seen(count);
        workers.ForEach(count, [&](std::size_t i) { seen[i].fetch_add(1); });
        for (const std::atomic<int> &value : seen) {
            all_once = all_once && value.load() == 1;
        }
    }
    std::printf("with %d: ", threads);
    Check("each number once, at every size", all_once);

    // Back to back, as frames are: a batch finished can't leak into the next.
    std::atomic<std::uint64_t> total = 0;
    for (int round = 0; round < 2000; round++) {
        workers.ForEach(100, [&](std::size_t i) { total.fetch_add(i); });
    }
    std::printf("with %d: ", threads);
    Check("many batches in a row", total.load() == 2000ull * 4950);

    bool caught = false;
    try {
        workers.ForEach(1000, [](std::size_t i) {
            if (i == 500) {
                throw std::runtime_error("no");
            }
        });
    } catch (const std::runtime_error &) {
        caught = true;
    }
    std::printf("with %d: ", threads);
    Check("a failure reaches the caller", caught);
    std::atomic<int> after = 0;
    workers.ForEach(100, [&](std::size_t) { after.fetch_add(1); });
    std::printf("with %d: ", threads);
    Check("and work carries on after it", after.load() == 100);

    std::atomic<int> job = 0;
    workers.Start([&] { job.store(1); });
    workers.Finish();
    std::printf("with %d: ", threads);
    Check("a job is done by Finish", job.load() == 1);

    workers.Start([] { throw std::runtime_error("no"); });
    caught = false;
    try {
        workers.Finish();
    } catch (const std::runtime_error &) {
        caught = true;
    }
    std::printf("with %d: ", threads);
    Check("a job's failure reaches Finish", caught);
    workers.Finish(); // only once

    // A batch while a job runs: the calling thread can do it all if it has to.
    std::atomic<bool> release = false;
    workers.Start([&] {
        while (!release.load()) {
            std::this_thread::yield();
        }
    });
    std::atomic<int> beside = 0;
    workers.ForEach(1000, [&](std::size_t) { beside.fetch_add(1); });
    release.store(true);
    workers.Finish();
    std::printf("with %d: ", threads);
    Check("work goes on beside a job", beside.load() == 1000);
}

} // namespace

int main() {
    for (const int threads : {1, 2, 6}) {
        Shares(threads);
    }
    {
        noktus::Workers workers(0);
        std::atomic<int> count = 0;
        workers.ForEach(1000, [&](std::size_t) { count.fetch_add(1); });
        Check("with none, the caller does it all", count.load() == 1000);
        bool ran = false;
        workers.Start([&] { ran = true; });
        Check("and a job runs at once", ran);
        workers.Finish();
        workers.Start([] { throw std::runtime_error("no"); });
        bool caught = false;
        try {
            workers.Finish();
        } catch (const std::runtime_error &) {
            caught = true;
        }
        Check("and its failure still comes from Finish", caught);
    }
    {
        // Started and never waited for, a job still runs.
        std::atomic<int> ran = 0;
        for (int i = 0; i < 200; i++) {
            noktus::Workers workers(1);
            workers.Start([&] { ran.fetch_add(1); });
        }
        Check("a job isn't lost when the workers stop", ran.load() == 200);
    }
    Check("a machine with nothing to spare has none", noktus::DefaultWorkers(2) == 0 && noktus::DefaultWorkers(1) == 0 && noktus::DefaultWorkers(0) == 0);
    Check("and it scales with cores", noktus::DefaultWorkers(4) == 2 && noktus::DefaultWorkers(6) == 4);
    Check("to 8 threads in all", noktus::DefaultWorkers(8) == 6 && noktus::DefaultWorkers(32) == 6);
    std::puts(g_failures == 0 ? "workers: passed" : "workers: FAILED");
    return g_failures == 0 ? 0 : 1;
}
