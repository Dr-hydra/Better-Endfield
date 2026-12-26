#pragma once

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>
#include <vector>
#ifdef __ANDROID__
#include <sched.h>
#endif

namespace betterendfieldnext {

// One team per BEM rewrite. The installer thread is worker 0; helpers are
// created on demand and reused across mip levels and textures.
class TextureWorkers {
public:
    ~TextureWorkers() {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_all();
        for (auto& thread : threads_) thread.join();
    }

    unsigned prepare(unsigned requested) {
        unsigned count = std::clamp(requested, 1u, limit_);
        while (threads_.size() + 1 < count) {
            try {
                threads_.emplace_back(&TextureWorkers::worker, this,
                    static_cast<unsigned>(threads_.size() + 1), generation_);
            } catch (const std::system_error&) {
                return limit_ = static_cast<unsigned>(threads_.size() + 1);
            } catch (const std::bad_alloc&) {
                return limit_ = static_cast<unsigned>(threads_.size() + 1);
            }
        }
        return count;
    }

    // Each index is unique. Even on failure all helpers must finish before
    // the caller can reset the codec or release the shared image buffers.
    void run(unsigned requested, const std::function<void(unsigned)>& task) {
        const unsigned count = prepare(requested);
        if (count == 1) return task(0);
        {
            std::lock_guard lock(mutex_);
            task_ = &task;
            count_ = count;
            pending_ = count - 1;
            error_ = nullptr;
            ++generation_;
        }
        ready_.notify_all();
        execute(0);
        std::unique_lock lock(mutex_);
        done_.wait(lock, [&] { return pending_ == 0; });
        task_ = nullptr;
        if (error_) std::rethrow_exception(error_);
    }

private:
    static unsigned availableCores() {
#ifdef __ANDROID__
        cpu_set_t allowed{};
        if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0) {
            const unsigned count = CPU_COUNT(&allowed);
            if (count) return count;
        }
#endif
        return std::max(1u, std::thread::hardware_concurrency());
    }

    void execute(unsigned index) {
        try {
            (*task_)(index);
        } catch (...) {
            std::lock_guard lock(mutex_);
            if (!error_) error_ = std::current_exception();
        }
    }

    void worker(unsigned index, unsigned seen) {
        std::unique_lock lock(mutex_);
        for (;;) {
            ready_.wait(lock, [&] { return stopping_ || generation_ != seen; });
            if (stopping_) return;
            seen = generation_;
            if (index >= count_) continue;
            lock.unlock();
            execute(index);
            lock.lock();
            if (--pending_ == 0) done_.notify_one();
        }
    }

    unsigned limit_ = availableCores();
    std::vector<std::thread> threads_;
    std::mutex mutex_;
    std::condition_variable ready_, done_;
    unsigned generation_ = 0, count_ = 0, pending_ = 0;
    bool stopping_ = false;
    const std::function<void(unsigned)>* task_ = nullptr;
    std::exception_ptr error_;
};

} // namespace betterendfieldnext
