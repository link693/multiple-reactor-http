#pragma once
#include <vector>
#include <memory>
#include <atomic>
#include <string>
#include "EventLoopThread.h"

class EventLoopThreadPool{
public:
    EventLoopThreadPool(EventLoop*baseLoop, const std::string& name = "Pool");
    ~EventLoopThreadPool();

    // 设置线程数量
    void setThreadNum(int numThreads) { numThreads_ = numThreads; };
    
    // 启动所有IO线程
    void start();

    // 轮询获取下一个EventLoop（主线程调用，用于分发新连接）
    EventLoop* getNextLoop();

    // 获取所有loops（用于统计）
    const std::vector<EventLoop*>& getAllLoops() const { return loops_; }

private:
    EventLoop* baseLoop_;       // 主线程loop
    std::string name_;
    bool start_;                // 是否开始
    int numThreads_;
    std::atomic_size_t next_;   //轮询索引

    std::vector<std::unique_ptr<EventLoopThread>> threads_;     //  线程池
    std::vector<EventLoop*> loops_;     // 子线程的loop指针（供外部使用）
};