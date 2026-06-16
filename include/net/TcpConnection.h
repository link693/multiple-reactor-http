#pragma once
#include <memory>
#include <functional>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include "Channel.h"
#include "EventLoop.h"
#include "Buffer.h"
#include "Socket.h"
#include <any>
#include <chrono>

/**
 * TcpConnection - 封装一条 TCP 连接（客户端 socket）
 * 职责：管理 socket 生命周期，处理读写事件，维护应用层缓冲区
 * 线程安全：所有操作必须在 EventLoop 所在线程执行
 * 生命周期：由 shared_ptr 管理，避免异步关闭时对象被提前销毁
 * 
 * 空闲超时由 EventLoop 统一堆定时器管理
 */
class TcpConnection : public std::enable_shared_from_this<TcpConnection> {
public:
    using ConnectionCallback = std::function<void(const std::shared_ptr<TcpConnection>&)>;
    using MessageCallback = std::function<void(const std::shared_ptr<TcpConnection>&, Buffer*)>;
    using CloseCallback = std::function<void(const std::shared_ptr<TcpConnection>&)>;

    // 构造：绑定事件循环、socket fd、连接 ID
    TcpConnection(EventLoop* loop, int sockfd, int connId);
    // 析构：自动关闭 socket（RAII）
    ~TcpConnection();

    // 设置回调（由 TcpServer 设置）
    void setConnectionCallback(const ConnectionCallback& cb) { connectionCallback_ = cb; }
    void setMessageCallback(const MessageCallback& cb) { messageCallback_ = cb; }
    void setCloseCallback(const CloseCallback& cb) { closeCallback_ = cb; }

    // 连接建立完成：注册到 epoll，开始监听可读（由 TcpServer 调用）
    void connectEstablished();
    // 连接销毁：从 epoll 移除，关闭 fd（由 TcpServer 或自身调用）
    void connectDestroyed();

    // 发送数据：非阻塞，数据先进入 outputBuffer，异步发送
    void send(const std::string& message);
    // 直接从 Buffer 发送，避免 retrieveAsString 的内存拷贝
    void send(Buffer* buffer);
    // sendfile 零拷贝发送文件内容
    void sendFile(int fileFd, off_t offset, size_t count);
    // 主动关闭：半关闭（发送 FIN），等待对端关闭（优雅关闭）
    void shutdown();

    // Getter 接口
    int id() const { return connId_; }
    int fd() const { return socket_.fd(); }
    bool connected() const { return state_ == State::Connected; }
    EventLoop* getLoop() const { return loop_; }
    Buffer* inputBuffer() { return inputBuffer_.get(); }

    // 设置/获取上下文（存储 HttpContext 等）
    void setContext(const std::any& context) { context_ = context; }
    const std::any& getContext() const { return context_; }
    std::any& getMutableContext() { return context_; }

private:
    enum class State { 
        Connecting,     // 初始状态：已创建，未加入 epoll
        Connected,      // 连接中：已加入 epoll，可读可写
        Disconnecting,  // 正在关闭：调用 shutdown 后，等待数据发完
        Disconnected    // 已关闭：已从 epoll 移除，fd 已 close
    };

    void setState(State s) { state_ = s; }

    // 内部逻辑，线程安全的内部方法
    void sendInLoop(const std::string& message);
    void sendInLoop(Buffer* buffer);  // 直接从 Buffer 发送
    void sendFileInLoop(int fileFd, off_t offset, size_t count);
    void shutdownInLoop();  // 在 IO 线程执行 shutdown

    // Keep-Alive 空闲超时（由 EventLoop 统一管理）
    void resetIdleTimer();
    void cancelIdleTimer();

    // Channel 事件回调（由 EventLoop 触发）
    void handleRead();  
    void handleWrite();
    void handleClose();  
    void handleError();  

    State state_;
    EventLoop* loop_;
    Socket socket_;
    int connId_;

    std::unique_ptr<Channel> channel_;
    std::unique_ptr<Buffer> inputBuffer_;
    std::unique_ptr<Buffer> outputBuffer_;
    int idleTimeoutSeconds_ = 30;
    EventLoop::TimerId idleTimerId_ = 0;  // EventLoop 统一管理的定时器ID
    std::chrono::steady_clock::time_point lastActiveTime_;  // 上次 IO 活跃时间

    ConnectionCallback connectionCallback_;
    MessageCallback messageCallback_;
    CloseCallback closeCallback_;

    std::any context_;
    std::atomic<bool> destroyed_{false};
};

using TcpConnectionPtr = std::shared_ptr<TcpConnection>;