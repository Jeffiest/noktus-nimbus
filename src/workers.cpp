#include "workers.hpp"

#include <algorithm>

namespace noktus {

namespace {

constexpr std::size_t kChunk = 16; // enough per turn that taking one costs little beside it
constexpr int         kOwnThreads = 2; // the game's and the renderer's

} // namespace

int DefaultWorkers(unsigned int cores) {
    return std::clamp(static_cast<int>(cores) - kOwnThreads, 0, kMostWorkers);
}

Workers::Workers(int threads) {
    try {
        for (int i = 0; i < threads; i++) {
            threads_.emplace_back([this] { Thread(); });
        }
    } catch (...) {
        // Fewer than asked for is fine: nothing depends on having any.
    }
}

Workers::~Workers() {
    {
        const std::scoped_lock guard(lock_);
        stop_ = true;
    }
    woken_.notify_all();
    for (std::thread &thread : threads_) {
        thread.join();
    }
}

void Workers::Help(Batch &batch) {
    while (true) {
        const std::size_t first = batch.next.fetch_add(kChunk);
        if (first >= batch.count) {
            return;
        }
        const std::size_t last = std::min(first + kChunk, batch.count);
        for (std::size_t i = first; i < last; i++) {
            try {
                (*batch.work)(i);
            } catch (...) {
                const std::scoped_lock guard(batch.failure_lock);
                if (!batch.failure) {
                    batch.failure = std::current_exception();
                }
            }
        }
        if (batch.done.fetch_add(last - first) + (last - first) == batch.count) {
            const std::scoped_lock guard(lock_);
            finished_.notify_all();
        }
    }
}

void Workers::Thread() {
    std::unique_lock guard(lock_);
    while (true) {
        woken_.wait(guard, [&] { return stop_ || job_ || (batch_ && batch_->next.load() < batch_->count); });
        // A job started is finished, even by a thread being told to stop.
        if (job_) {
            const std::function<void()> job = std::move(job_);
            job_ = nullptr;
            guard.unlock();
            std::exception_ptr failure;
            try {
                job();
            } catch (...) {
                failure = std::current_exception();
            }
            guard.lock();
            job_failure_ = failure;
            job_running_ = false;
            finished_.notify_all();
            continue;
        }
        if (stop_) {
            return;
        }
        // Held by this thread too, since the batch may finish and go while it's still looking at it.
        const std::shared_ptr<Batch> batch = batch_;
        guard.unlock();
        Help(*batch);
        guard.lock();
    }
}

void Workers::ForEach(std::size_t count, const std::function<void(std::size_t)> &work) {
    if (count == 0) {
        return;
    }
    if (threads_.empty() || count <= kChunk) {
        for (std::size_t i = 0; i < count; i++) {
            work(i);
        }
        return;
    }
    const auto batch = std::make_shared<Batch>();
    batch->work = &work;
    batch->count = count;
    {
        const std::scoped_lock guard(lock_);
        batch_ = batch;
    }
    woken_.notify_all();
    Help(*batch);
    std::unique_lock guard(lock_);
    finished_.wait(guard, [&] { return batch->done.load() == count; });
    batch_ = nullptr;
    guard.unlock();
    if (batch->failure) {
        std::rethrow_exception(batch->failure);
    }
}

void Workers::Start(std::function<void()> job) {
    if (threads_.empty()) {
        try {
            job();
        } catch (...) {
            job_failure_ = std::current_exception(); // for Finish, as with a worker
        }
        return;
    }
    {
        const std::scoped_lock guard(lock_);
        job_ = std::move(job);
        job_running_ = true;
    }
    woken_.notify_all();
}

void Workers::Finish() {
    std::unique_lock guard(lock_);
    finished_.wait(guard, [&] { return !job_running_; });
    if (job_failure_) {
        const std::exception_ptr failure = job_failure_;
        job_failure_ = nullptr;
        std::rethrow_exception(failure);
    }
}

} // namespace noktus
