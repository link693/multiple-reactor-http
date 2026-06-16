#include "TcpServer.h"

TcpServer::TcpServer(EventLoop* loop, int port)
    : loop_(loop), 
      acceptor_(new Acceptor(loop, port)),
      threadPool_(new EventLoopThreadPool(loop, "IOThread"))  // 线程池，默认 0 线程
{
    acceptor_->setNewConnectionCallback(
        std::bind(&TcpServer::newConnection, this, std::placeholders::_1));
}

TcpServer::~TcpServer() {
    // 1. 向每个连接所属的 IO 线程投递 connectDestroyed 任务。
    //    connectDestroyed 内部会调用 channel_->disableAll()（epoll_ctl DEL），
    //    必须在 channel 注册的 IO 线程执行，不能在本线程直接调用。
    for (auto& pair : connections_) {
        TcpConnectionPtr conn(pair.second);
        EventLoop* ioLoop = conn->getLoop();
        ioLoop->runInLoop([conn]() {
            conn->connectDestroyed();
        });
    }

    // 2. 停止 IO 线程池并 join 所有线程，确保上面投递的任务都被执行完。
    //    同时避免在后续清理 connections_ 时仍有 IO 线程并发访问 map。
    threadPool_.reset();

    // 3. 清空连接表。
    connections_.clear();
}

void TcpServer::start() {
    // 先启动 IO 线程池（创建子线程，启动 EventLoop::loop()）
    threadPool_->start();
    
    // 再开始监听（主线程 accept）
    // 如果顺序反了，可能出现：accept 到新连接，但 IO 线程还没启动，无法分发。
    acceptor_->listen();
}

/**
 * 【主线程执行】新连接到达回调（Acceptor 触发）
 * 
 * 【多线程关键逻辑】：
 * 1. 轮询选择 IO 线程（Round Robin：0,1,2,3,0,1,2,3...）
 * 2. 通过 runInLoop() 将任务投递到该 IO 线程
 * 
 * 【为什么用 runInLoop 而不是直接调用？】
 * 答：epoll_ctl 是线程不安全的（每个线程有自己的 epollfd）。
 *     必须保证：在哪个线程的 epoll 注册 fd，就由哪个线程执行 epoll_ctl。
 *     runInLoop 内部通过 eventfd 唤醒目标线程，确保操作在正确线程执行。
 */
void TcpServer::newConnection(int sockfd) {
    // 轮询获取下一个 IO 线程的 EventLoop
    EventLoop* ioLoop = threadPool_->getNextLoop();
    
    // 【跨线程投递】将连接创建任务发送到 IO 线程的任务队列
    // 该函数会：1) 加入队列 2) write(eventfd) 唤醒 IO 线程 3) IO 线程执行回调
    ioLoop->runInLoop(
        std::bind(&TcpServer::createConnectionInLoop, this, sockfd, ioLoop)
    );
}

/**
 * 【IO 线程执行】创建 TcpConnection 并注册到 epoll
 * 
 * 【为什么这个函数必须在 IO 线程执行？】
 * 答：里面调用了 conn->connectEstablished() -> channel_->enableReading() -> epoll_ctl()。
 *     必须在目标 IO 线程执行，否则 epoll_ctl 操作的是别的线程的 epoll 实例。
 */
void TcpServer::createConnectionInLoop(int sockfd, EventLoop* ioLoop) {
    int connId = nextConnId_++;  // 【原子操作】多线程安全自增
    
    // 创建连接时绑定到 ioLoop（Sub Loop），不是主线程的 loop_！
    std::shared_ptr<TcpConnection> conn(new TcpConnection(ioLoop, sockfd, connId));
    
    // 【线程安全】操作共享 map 需要加锁
    // 虽然每个连接的操作在固定线程，但 map 的插入可能并发（主线程在插入，其他线程在删除）
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connections_[connId] = conn;
    }
    
    // 设置回调：TcpConnection 的关闭回调会调用 removeConnection
    conn->setConnectionCallback(connectionCallback_);
    conn->setMessageCallback(messageCallback_);
    conn->setCloseCallback(
        std::bind(&TcpServer::removeConnection, this, std::placeholders::_1));
    
    // 在该 IO 线程的 epoll 中注册 connfd（EPOLLIN）
    // 从此这个连接的所有读写事件都在这个 IO 线程处理，无需加锁
    conn->connectEstablished();
}

/**
 * 线程安全的连接移除
 *
 * 【调用场景】：连接断开时由 TcpConnection 的 closeCallback_ 触发（IO 线程）。
 *
 * 【处理策略】：
 * 1. 先在调用线程加锁从 connections_ 中 erase，避免多线程同时修改 map。
 * 2. 将 connectDestroyed() 投递到 conn 自己所属的 IO 线程延迟执行：
 *    - connectDestroyed 内部会调用 channel_->disableAll()（即 epoll_ctl DEL），
 *      必须在 channel 注册的 IO 线程执行；
 *    - 延迟到本轮 epoll activeChannels 遍历结束后再执行，避免遍历中删除当前 channel。
 */
void TcpServer::removeConnection(const TcpConnectionPtr& conn) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connections_.erase(conn->id());
    }

    conn->getLoop()->queueInLoop([conn]() {
        conn->connectDestroyed();
    });
}