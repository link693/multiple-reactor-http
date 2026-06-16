#pragma once
#include <thread>
#include <mutex>
#include <condition_variable>
#include <string>
#include "EventLoop.h"

// 创建EventLoop
class EventLoopThread{
public:
    explicit EventLoopThread(const std::string& name = "IOThread");
    ~EventLoopThread();

    // 启动线程，返回EventLoop指针
    EventLoop* startLoop();

private:
    void threadFunc();      // 线程入口

    EventLoop* loop_;       // 子线程创建的EventLoop指针
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool start_;
    std::string name_;      // 线程是否启动
};