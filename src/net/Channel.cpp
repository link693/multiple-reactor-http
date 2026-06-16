#include "Channel.h"
#include "EventLoop.h"
#include <sys/epoll.h>

// 构造：初始化成员，events/revents 初始为 0
Channel::Channel(EventLoop* loop, int fd)
    : loop_(loop), fd_(fd), events_(0), revents_(0)
    {}

//析构：自动从 Poller 移除（避免 fd 复用时残留事件）
Channel::~Channel() {
    // 析构时强制从Poller移除，不管events_是否为0
    if (loop_ && fd_ >= 0) {
        remove();
    }
    // 不要在这里 close(fd)，TcpConnection 负责 close
}

// 使能读事件：位或操作添加 EPOLLIN，然后调用 update 通知 epoll
void Channel::enableReading() {
    events_ |= EPOLLIN;
    update();
}

void Channel::enableWriting() {
    events_ |= EPOLLOUT;
    update();
}

void Channel::disableWriting() {
    events_ &= ~EPOLLOUT;
    update();
}

void Channel::disableAll() {
    if (events_ == 0) return; 
    events_ = 0;    // 清空所有标志
    update();
}



/**
 * handleEvent - 事件分发核心
 * 
 * 调用顺序：
 * 1. 先检查错误/关闭（EPOLLHUP/EPOLLERR），避免无效读写
 * 2. 检查可读（EPOLLIN），调用 readCallback（业务层读取数据）
 * 3. 检查可写（EPOLLOUT），调用 writeCallback（通常用于发送大数据）
 * 
 * 注意：revents_ 由 Poller 在 epoll_wait 返回后设置
 */
void Channel::handleEvent()
{
    // EPOLLHUP：对端关闭（但如果没有 EPOLLIN，说明没数据可读，直接回调关闭）
    if ((revents_ & EPOLLHUP) && !(revents_ & EPOLLIN))
    {
        if (closeCallback_) closeCallback_();
        return;
    }
    
    // EPOLLERR：错误事件（如连接重置）
    if (revents_ & EPOLLERR)
    {
        if (errorCallback_) errorCallback_();
        return;
    }

    // EPOLLIN：可读事件（包括普通数据和紧急数据 EPOLLPRI）
    if (revents_ & (EPOLLIN | EPOLLPRI))
    {
        if (readCallback_) readCallback_();
    }

    // EPOLLOUT：可写事件（socket 发送缓冲区有空闲）
    if (revents_ & EPOLLOUT)
    {
        if (writeCallback_) writeCallback_();
    }
}

// 通知 EventLoop 更新 Poller：这是 Channel 与 Poller 交互的唯一通道
// 单线程版：直接同步调用；多线程版：此处应改为队列异步调用
void Channel::update() {
    if (loop_) {
        loop_->updateChannel(this);
    }
}

void Channel::remove() {
    if (loop_) {
        loop_->removeChannel(this);
    }
}