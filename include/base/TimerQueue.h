#pragma once
#include <functional>
#include <set>
#include <unordered_map>
#include <chrono>

/**
 * TimerQueue - 定时器队列
 *
 * 职责：管理到期时间触发的回调，替代每个连接一个 timerfd 的方案。
 * 实现：用 std::set 按过期时间排序（最小堆），unordered_map 支持 O(1) 取消。
 *
 * 线程安全：由调用方保证在 EventLoop 所在线程使用。
 */
class TimerQueue {
public:
    using TimerId = uint64_t;
    using TimerCallback = std::function<void()>;

    TimerQueue();
    ~TimerQueue() = default;

    // 添加一个 delaySeconds 秒后触发的定时器，返回 TimerId 用于取消
    TimerId addTimer(double delaySeconds, TimerCallback cb);

    // 取消定时器，不存在或已到期则静默忽略
    void cancelTimer(TimerId timerId);

    // 处理所有已到期定时器
    void processExpiredTimers();

    // 返回最近到期时间，用于设置 epoll_wait 超时
    std::chrono::steady_clock::time_point nearestExpiration() const;

    // 是否没有定时器
    bool empty() const { return timerQueue_.empty(); }

private:
    TimerId nextTimerId_ = 1;

    // 按过期时间排序，快速找到最近到期定时器
    std::set<std::pair<std::chrono::steady_clock::time_point, TimerId>> timerQueue_;

    // 通过 TimerId 查找定时器信息，支持 O(1) 取消
    std::unordered_map<TimerId, std::pair<std::chrono::steady_clock::time_point, TimerCallback>> timers_;
};
