#pragma once
#include "Socket.h"
#include <memory>
#include <functional>

class EventLoop;
class Channel;

/**
 * Acceptor - 监听新连接接受器
 * 职责：封装 listenfd，处理新连接到达时的 accept 操作
 * 设计：内部持有一个 Channel（监听 listenfd），通过回调通知上层创建连接
 */
class Acceptor {
public:
    using NewConnectionCallback = std::function<void(int sockfd)>;
    
    // socket + bind
    Acceptor(EventLoop* loop, uint16_t port);
    ~Acceptor();
    
    // listen
    // 将sfd加入epoll，sfd(channel)就绪时，就是要链接，启动回调
    // 开始监听：bind -> listen -> 注册到 epoll
    void listen();
    
    // 设置新连接回调（由 TcpServer/EchoServer 设置）
    void setNewConnectionCallback(NewConnectionCallback cb) { 
        newConnCallback_ = std::move(cb); 
    }
    
    bool listening() const { return listening_; }

private:
    // listenfd 可读时的回调（内部调用）
    void handleRead();
    
    EventLoop* loop_;
    Socket listenSocket_;
    bool listening_;
    std::unique_ptr<Channel> listenChannel_;
    NewConnectionCallback newConnCallback_;
};