#pragma once

#include <chrono>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace emerick::engine {

// We hold members weakly, so each member's owners decide how long its worker thread polls it. A set without a thread
// polls only when its owner calls pollAll, on the one thread that also adds to it, so it takes no lock.
template <class T>
class PollingSet {
public:
    PollingSet(std::chrono::microseconds period, bool threaded) : threaded_(threaded) {
        if (threaded) {
            thread_ = std::jthread([this, period](const std::stop_token& stop) {
                while (!stop.stop_requested()) {
                    pollAll();
                    std::this_thread::sleep_for(period);
                }
            });
        }
    }

    void add(const std::shared_ptr<T>& member) {
        const std::unique_lock lock = locked();
        members_.push_back(member);
    }

    void pollAll() {
        const std::unique_lock lock = locked();
        std::erase_if(members_, [](const std::weak_ptr<T>& member) {
            const std::shared_ptr<T> alive = member.lock();
            if (alive) {
                alive->poll();
            }
            return !alive;
        });
    }

private:
    std::unique_lock<std::mutex> locked() {
        return threaded_ ? std::unique_lock(mutex_) : std::unique_lock<std::mutex>();
    }

    bool threaded_;
    std::mutex mutex_;
    std::vector<std::weak_ptr<T>> members_;
    std::jthread thread_;
};

}  // namespace emerick::engine
