#include "TimerQueue.h"

TimerQueue::TimerQueue() : nextTimerId_(1) {}

TimerQueue::TimerId TimerQueue::addTimer(double delaySeconds, TimerCallback cb) {
    auto expiration = std::chrono::steady_clock::now() +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(delaySeconds));

    TimerId id = nextTimerId_++;
    timerQueue_.insert({expiration, id});
    timers_[id] = {expiration, std::move(cb)};
    return id;
}

void TimerQueue::cancelTimer(TimerId timerId) {
    auto it = timers_.find(timerId);
    if (it != timers_.end()) {
        timerQueue_.erase({it->second.first, timerId});
        timers_.erase(it);
    }
}

void TimerQueue::processExpiredTimers() {
    auto now = std::chrono::steady_clock::now();
    while (!timerQueue_.empty()) {
        auto it = timerQueue_.begin();
        if (it->first > now) {
            break;  // 最近的一个还没到期
        }

        TimerId id = it->second;
        auto cbIt = timers_.find(id);
        if (cbIt != timers_.end()) {
            auto cb = std::move(cbIt->second.second);
            timers_.erase(cbIt);
            timerQueue_.erase(it);
            cb();  // 执行回调（回调里可以添加/取消定时器，是安全的）
        } else {
            // 定时器已被取消但还在 timerQueue_ 里（理论上不会发生，防御）
            timerQueue_.erase(it);
        }
    }
}

std::chrono::steady_clock::time_point TimerQueue::nearestExpiration() const {
    if (timerQueue_.empty()) {
        return std::chrono::steady_clock::time_point::max();
    }
    return timerQueue_.begin()->first;
}
