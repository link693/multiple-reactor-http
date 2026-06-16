#include "EventLoopThreadPool.h"
#include <cstdio>

EventLoopThreadPool::EventLoopThreadPool(EventLoop* baseLoop, const std::string& name)
    : baseLoop_(baseLoop), name_(name), start_(false), numThreads_(0), next_(0)
    {}
EventLoopThreadPool::~EventLoopThreadPool() = default;

void EventLoopThreadPool::start() {
    start_ = true;

    for (int i = 0; i < numThreads_; ++i)
    {
        // 获取线程名
        std::string threadName = name_ + "-" + std::to_string(i);

        // 启动线程
        auto t = std::make_unique<EventLoopThread>(threadName);
        EventLoop* loop = t->startLoop();
        loops_.push_back(loop);
        threads_.push_back(std::move(t));
    }
}

EventLoop* EventLoopThreadPool::getNextLoop() {
    // 如果没开多线程，就用主线程处理（退化回单线程）
    if (loops_.empty()) {
        return baseLoop_;
    }

    // 轮询：0,1,2,3...0,1,2,3...
    size_t index = next_.fetch_add(1) % loops_.size();
    return loops_[index];
}