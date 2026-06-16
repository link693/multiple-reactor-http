#pragma once
#include <map>
#include <memory>
#include <functional>
#include <atomic>
#include <mutex>
#include "Acceptor.h"
#include "TcpConnection.h"
#include "EventLoop.h"
#include "EventLoopThreadPool.h"

/**
 * TcpServer - TCP 服务器主类
 * 职责：管理整个服务器的生命周期，持有 Acceptor 监听新连接，
 *       维护连接列表（connId -> TcpConnection），分发业务回调
 * 线程模型：单线程，所有操作都在 EventLoop 所在线程执行
 */
class TcpServer {
public:
    // 连接状态回调：新连接建立或断开时触发（可用于日志、计数）
    using ConnectionCallback = std::function<void(const std::shared_ptr<TcpConnection>&)>;
    // 消息回调：收到客户端数据时触发（业务逻辑入口）
    using MessageCallback = std::function<void(const std::shared_ptr<TcpConnection>&, Buffer*)>;

    // 构造：绑定事件循环和监听端口
    TcpServer(EventLoop* loop, int port);
    // 析构：清理所有现存连接（触发关闭回调）
    ~TcpServer();

    // 设置回调（必须在 start() 前调用）
    void setConnectionCallback(const ConnectionCallback& cb) { connectionCallback_ = cb; }
    void setMessageCallback(const MessageCallback& cb) { messageCallback_ = cb; }

    // 设置 IO 线程数量（0=单线程，>=1=多线程），必须在 start() 前调用
    void setThreadNum(int numThreads) { threadPool_->setThreadNum(numThreads); }

    // 启动服务器：开始监听端口，接受新连接
    void start();

private:
    // Acceptor 回调：有新连接到达时创建 TcpConnection 对象
    void newConnection(int sockfd);
    // 在 IO 线程中创建连接（关键！）
    void createConnectionInLoop(int sockfd, EventLoop* ioLoop);
    // TcpConnection 回调：连接关闭时从列表移除，自动判断线程，线程安全移除
    void removeConnection(const std::shared_ptr<TcpConnection>& conn);

    EventLoop* loop_;                              // 所属事件循环（Reactor）
    std::unique_ptr<Acceptor> acceptor_;           // 监听 acceptor（封装 listenfd）
    std::unique_ptr<EventLoopThreadPool> threadPool_;  // IO线程池
    std::map<int, std::shared_ptr<TcpConnection>> connections_;  // 连接列表（ID -> 对象）
    std::atomic<int> nextConnId_{1};               // 连接 ID 自增器（原子，线程安全）

    ConnectionCallback connectionCallback_;        // 连接建立/断开通知
    MessageCallback messageCallback_;              // 消息到达通知
    std::mutex mutex_;                             // 保护 connections_（多线程访问 map）
};