#pragma once
#include <thread>
#include <mutex>
#include <atomic>
#include <memory>
#include <vector>
#include <functional>
#include <chrono>

class Poller;
class Channel;
class TimerQueue;

/**
 * EventLoop - 事件循环
 * 职责：管理Poller，运行事件循环，分发事件到Channel回调
 * 定时器由 TimerQueue 管理（替代每个连接一个timerfd的方案）
 */
class EventLoop {
public:
    using TimerId = uint64_t;
    using TimerCallback = std::function<void()>;
public:
    EventLoop();
    ~EventLoop();
    
    // 进行事件循环while(1)
    void loop();
    
    // ========== 多线程 ==========
    // 执行线程任务
    void runInLoop(std::function<void()> cb);
    
    // 将任务加入队列并唤醒
    void queueInLoop(std::function<void()> cb);
    
    // 判断当前线程是否是该EventLoop所在线程（用于断言检查）
    bool isInLoopThread() const { return threadId_ == std::this_thread::get_id(); }
    
    // ========== 共有 ==========
    // 退出循环
    void quit() { quit_ = true; wakeup(); }

    // 供Channel调用，更新/移除epoll监听
    void updateChannel(Channel* channel);
    void removeChannel(Channel* channel);

    // ========== 定时器管理 ==========
    // delaySeconds 秒后执行回调
    TimerId runAfter(double delaySeconds, TimerCallback cb);
    // 取消定时器（安全调用：已到期或不存在则静默忽略）
    void cancelTimer(TimerId timerId);

private:
    void wakeup();                      // write(eventfd)唤醒子线程
    void handleWakeup();                // eventfd可读时的回调
    void doPendingFunctors();           // 执行跨线程投递的任务
    
    std::atomic<bool> quit_;            // 退出标志
    std::thread::id threadId_;          // 记录所属线程ID

    int wakeupFd_;                              // eventfd，用于跨线程唤醒
    std::unique_ptr<Channel> wakeupChannel_;    // 监听wakeupFd_
    
    std::mutex mutex_;                                      // 保护pendingFunctors_
    std::vector<std::function<void()>> pendingFunctors_;    // 跨线程投递的任务队列
    std::atomic<bool> callingPendingFunctors_;              // 是否正在执行回调（防止死锁）

    std::unique_ptr<Poller> poller_;        // epoll操作
    std::vector<Channel*> activeChannels_;  // 活跃的fd

    std::unique_ptr<TimerQueue> timerQueue_; // 定时器队列
};
