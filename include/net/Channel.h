#pragma once
#include <functional>
#include <sys/epoll.h>

class EventLoop;

/**
 * Channel - 封装 fd 和回调，是事件处理的核心单元
 * 
 * 职责：
 * 1. 保存一个 fd（socket）和关心的事件（EPOLLIN/EPOLLOUT）
 * 2. 绑定回调函数：可读/可写/关闭/错误时该调用谁
 * 3. 与 Poller 交互：通过 enableReading 等接口修改 epoll 监听事件
 * 
 * 生命周期：由 EchoServer 用 unique_ptr 管理，连接关闭时自动销毁，析构时关闭 fd
 */
/**
 * channel 是 struct epoll_event的映射，EventLoop是管理多个channel
 */
class Channel {
public:
    // 回调类型：无参数，用 lambda/bind 捕获具体信息
    using EventCallback = std::function<void()>;
    
    // 构造：必须绑定所属 EventLoop 和 fd
    Channel(EventLoop* loop, int fd);
    // 析构：自动从 Poller 移除
    ~Channel();
    
    // 设置回调（四个事件类型，通常只关心 read 和 close）
    void setReadCallback(EventCallback cb) { readCallback_ = std::move(cb); }
    void setWriteCallback(EventCallback cb) { writeCallback_ = std::move(cb); }
    void setCloseCallback(EventCallback cb) { closeCallback_ = std::move(cb); }
    void setErrorCallback(EventCallback cb) { errorCallback_ = std::move(cb); }
    
    // 使能事件：修改 events_ 位掩码，并通知 Poller 更新 epoll
    void enableReading();   // 添加 EPOLLIN（关注可读）
    void enableWriting();   // 添加 EPOLLOUT（关注可写，用于大文件发送）
    void disableWriting();  // 移除 EPOLLOUT
    void disableAll();      // 移除所有事件（从 epoll 删除）
    
    // 事件处理入口：由 EventLoop 在 epoll_wait 返回后调用
    void handleEvent();
    
    // Getter/Setter
    int fd() const { return fd_; }
    int events() const { return events_; }
    void setRevents(int revents) { revents_ = revents; }  // Poller 设置实际发生的事件
    bool isWriting() const { return events_ & EPOLLOUT; }  // 是否正在监听可写
    bool isReading() const { return events_ & EPOLLIN; }   // 是否正在监听可读  
    bool isNoneEvent() const { return events_ == 0; }     // 是否未监听任何事件                                // 从 Poller 中彻底移除（EPOLL_CTL_DEL）

private:
    // 内部方法：通知 EventLoop 更新 Poller（epoll_ctl）
    void update();
    void remove();
    
    EventLoop* loop_;       // 所属事件循环（通过它操作 Poller）
    int fd_;                // 封装的文件描述符
    int events_;            // 关心的事件（位掩码，如 EPOLLIN|EPOLLOUT）
    int revents_;           // 实际发生的事件（epoll_wait 返回的，由 Poller 设置）
    // revents_有events_要的就发生事件
    
    EventCallback readCallback_;
    EventCallback writeCallback_;
    EventCallback closeCallback_;
    EventCallback errorCallback_;
};