#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace noktus {

/** Workers at most: with the game's and the renderer's own threads, 8 in all. */
inline constexpr int kMostWorkers = 6;

/** Threads that share out work. With none, everything runs on the calling thread, so nothing depends on there being any. */
class Workers {
public:
    explicit Workers(int threads);
    ~Workers();

    Workers(const Workers &) = delete;
    Workers &operator=(const Workers &) = delete;

    int Threads() const { return static_cast<int>(threads_.size()); }

    /** Calls work once for each number below count, spread over the workers and the calling thread, and returns when all are done. Rethrows the first exception. One at a time. */
    void ForEach(std::size_t count, const std::function<void(std::size_t)> &work);

    /** Starts a job to finish later, on a worker. With none, it runs now, and what it throws still comes from Finish. One at a time. It runs, even if the Workers go first. */
    void Start(std::function<void()> job);

    /** Waits for the job from Start, if there is one, and rethrows what it threw. */
    void Finish();

private:
    struct Batch {
        const std::function<void(std::size_t)> *work = nullptr;
        std::size_t                              count = 0;
        std::atomic<std::size_t>                 next = 0;
        std::atomic<std::size_t>                 done = 0;
        std::exception_ptr                       failure;
        std::mutex                               failure_lock;
    };

    void Thread();
    void Help(Batch &batch);

    std::vector<std::thread> threads_;
    std::mutex               lock_;
    std::condition_variable  woken_;
    std::condition_variable  finished_;
    std::shared_ptr<Batch>   batch_;
    std::function<void()>    job_;
    bool                     job_running_ = false;
    std::exception_ptr       job_failure_;
    bool                     stop_ = false;
};

/** Threads worth having beside a game's and a renderer's own: together they make at most 8, and with nothing to spare there are none. */
int DefaultWorkers(unsigned int cores);

} // namespace noktus
