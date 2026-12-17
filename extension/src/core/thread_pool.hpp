#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace extdb4 {

// Native C++17 worker thread pool replacing Boost.Asio + Boost.Thread.
class ThreadPool {
public:
    ThreadPool() = default;
    ~ThreadPool() { stop(); }

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    void start(std::size_t thread_count) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (running_) return;
        if (thread_count == 0) thread_count = 2;
        stop_requested_ = false;
        running_ = true;
        workers_.reserve(thread_count);
        for (std::size_t i = 0; i < thread_count; ++i) {
            workers_.emplace_back([this] { worker_loop(); });
        }
    }

    void stop() {
        std::vector<std::thread> to_join;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_) return;
            stop_requested_ = true;
            running_ = false;
            to_join.swap(workers_);
        }
        cv_.notify_all();
        for (auto& t : to_join) {
            if (t.joinable()) {
                t.join();
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.clear();
    }

    bool post(std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_ || stop_requested_) return false;
            queue_.push_back(std::move(task));
        }
        cv_.notify_one();
        return true;
    }

    std::size_t pending_tasks() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    std::size_t worker_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return workers_.size();
    }

    bool is_running() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return running_;
    }

private:
    void worker_loop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                cv_.wait(lock, [this] {
                    return stop_requested_ || !queue_.empty();
                });
                if (stop_requested_ && queue_.empty()) {
                    return;
                }
                task = std::move(queue_.front());
                queue_.pop_front();
            }
            if (task) {
                try {
                    task();
                } catch (...) {
                    // Prevent an uncaught task exception from terminating the worker thread
                }
            }
        }
    }

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::vector<std::thread> workers_;
    bool running_ = false;
    bool stop_requested_ = false;
};

} // namespace extdb4
