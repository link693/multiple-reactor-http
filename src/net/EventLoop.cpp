#include "EventLoop.h"
#include "Poller.h"
#include "Channel.h"
#include "TimerQueue.h"
#include <sys/eventfd.h>
#include <unistd.h>
#include <iostream>
#include <cassert>

EventLoop::EventLoop()
    : quit_(false),
      threadId_(std::this_thread::get_id()),  // 记录所属线程ID（关键！）
      callingPendingFunctors_(false),
      poller_(std::make_unique<Poller>()),
      timerQueue_(std::make_unique<TimerQueue>())
{
    // 创建eventfd用于线程间唤醒（EFD_NONBLOCK非阻塞，EFD_CLOEXEC子进程不继承）
    wakeupFd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeupFd_ < 0) {
        perror("eventfd");
        abort();
    }
    
    // 将wakeupFd包装成Channel，注册到epoll监听可读事件
    wakeupChannel_ = std::make_unique<Channel>(this, wakeupFd_);
    wakeupChannel_->setReadCallback([this]() { handleWakeup(); });
    wakeupChannel_->enableReading();
}

EventLoop::~EventLoop() 
{
    // disable（从epoll移除,并删除）
    wakeupChannel_->disableAll();
    wakeupChannel_.reset();
    close(wakeupFd_);
}

void EventLoop::loop() {
    // 断言：必须在创建该对象的线程调用（one loop per thread）
    assert(isInLoopThread());
  
    while (!quit_) {
        activeChannels_.clear();
        
        // 计算 epoll_wait 超时：最近定时器还有多久到期
        int timeoutMs = -1;
        if (!timerQueue_->empty()) {
            auto now = std::chrono::steady_clock::now();
            auto nearest = timerQueue_->nearestExpiration();
            auto diff = std::chrono::duration_cast<std::chrono::milliseconds>(nearest - now).count();
            timeoutMs = (diff < 0) ? 0 : static_cast<int>(diff);
        }
        
        // 阻塞等待：被定时器超时、wakeup()唤醒、或有IO事件唤醒
        poller_->poll(activeChannels_, timeoutMs);
        
        // 处理IO事件（如连接可读、可写）
        for (Channel* channel : activeChannels_) {
            channel->handleEvent();
        }
        
        // 处理到期定时器（放在IO事件之后，跨线程任务之前）
        timerQueue_->processExpiredTimers();
        
        // 执行跨线程投递的任务
        doPendingFunctors();
    }
}

// ========== 多线程核心实现 ==========

// 当前线程无法处理，丢给别的线程（也可以是自己）
void EventLoop::runInLoop(std::function<void()> cb) {
    // 是当前线程就做，不是当前线程就放任务队列再做
    if (isInLoopThread()) {
        cb();
    } else {
        // 跨线程：安全入队并唤醒
        queueInLoop(std::move(cb));
    }
}

void EventLoop::queueInLoop(std::function<void()> cb) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pendingFunctors_.push_back(std::move(cb));
    }
    
    /**
     * 必须唤醒的场景：
     * 1. 调用者是其他线程（需要唤醒IO线程来处理新任务）
     * 2. 调用者是同线程，但正在执行回调
     */
     // 同线程没进行回调时就不用wakeup，因为会在本轮做完，不要留下一轮
    if (!isInLoopThread() || callingPendingFunctors_) {
        wakeup();
    }
}

void EventLoop::wakeup() {
    // 往eventfd写1，epoll_wait会立即返回（即使超时时间未到）
    uint64_t one = 1;
    ssize_t n = write(wakeupFd_, &one, sizeof(one));
    if (n != sizeof(one)) {
        std::cerr << "EventLoop::wakeup() writes " << n << " bytes instead of 8\n";
    }
}

// 子线程完成后，再变为可读
void EventLoop::handleWakeup() {
    // 读走数据，清理eventfd计数器（否则epoll会一直认为可读）
    uint64_t one;
    ssize_t n = read(wakeupFd_, &one, sizeof(one));
    if (n != sizeof(one)) {
        std::cerr << "EventLoop::handleWakeup() reads " << n << " bytes instead of 8\n";
    }
}

void EventLoop::doPendingFunctors() {
    std::vector<std::function<void()>> functors;
    callingPendingFunctors_ = true;
    
    /**
     * 优化：用swap取出所有任务，立即释放锁
     * 这样执行回调时无锁，且允许回调中再次queueInLoop（不会死锁）
     */
    {
        std::lock_guard<std::mutex> lock(mutex_);
        functors.swap(pendingFunctors_);
    }
    
    // 无锁执行（此时其他线程可以安全地往pendingFunctors_加任务）
    for (const auto& f : functors) {
        f();
    }
    callingPendingFunctors_ = false;
}

// ========== 定时器管理实现 ==========

EventLoop::TimerId EventLoop::runAfter(double delaySeconds, TimerCallback cb) {
    return timerQueue_->addTimer(delaySeconds, std::move(cb));
}

void EventLoop::cancelTimer(TimerId timerId) {
    timerQueue_->cancelTimer(timerId);
}

// 调用epoll_ctl
void EventLoop::updateChannel(Channel* channel) {
    poller_->updateChannel(channel);
}
void EventLoop::removeChannel(Channel* channel) {
    poller_->removeChannel(channel);
}
