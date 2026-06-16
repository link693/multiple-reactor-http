#include "EventLoopThread.h"
#include <mutex>

EventLoopThread::EventLoopThread(const std::string& name)
    : loop_(nullptr), start_(false), name_(name)
    {}

EventLoopThread::~EventLoopThread() {
    if (start_)
    {
        loop_->quit();
        thread_.join();
    }
}

EventLoop* EventLoopThread::startLoop()
{
    start_ = true;
    thread_ = std::thread(&EventLoopThread::threadFunc, this);

    // 等待子线程创建好EventLoop
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this](){
        return loop_ != nullptr;
    });

    return loop_;
}

void EventLoopThread::threadFunc()
{
    EventLoop loop; // 在子线程栈上创建，保证one loop per thread

    {
        std::unique_lock<std::mutex> lock(mutex_);
        loop_ = &loop;
        cv_.notify_one();       // 通知主线程：我准备好了
    }

    loop.loop();    // 开始事件循环（阻塞在这里）

    // loop跳出后（quit_ = true），清理
    loop_ = nullptr;
}