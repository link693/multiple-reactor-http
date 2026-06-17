#include "TcpConnection.h"
#include <sys/sendfile.h>

TcpConnection::TcpConnection(EventLoop* loop, int sockfd, int connId)
    : state_(State::Connecting),
      loop_(loop),
      socket_(sockfd),
      connId_(connId),
      channel_(new Channel(loop, sockfd)),
      inputBuffer_(new Buffer()),
      outputBuffer_(new Buffer()),
      destroyed_(false)
{
    channel_->setReadCallback(std::bind(&TcpConnection::handleRead, this));
    channel_->setWriteCallback(std::bind(&TcpConnection::handleWrite, this));
    channel_->setCloseCallback(std::bind(&TcpConnection::handleClose, this));
    channel_->setErrorCallback(std::bind(&TcpConnection::handleError, this));
    // 不再每个连接创建 timerfd，由 EventLoop 统一管理
}

TcpConnection::~TcpConnection() {
    // 定时器由 EventLoop 统一管理，不需要在这里 close fd
}

void TcpConnection::connectEstablished() {
    if (destroyed_.load()) return;

    setState(State::Connected);
    channel_->enableReading();
    resetIdleTimer();  // 注册 EventLoop 统一管理的空闲超时定时器

    if (connectionCallback_) {
        connectionCallback_(shared_from_this());
    }
}

void TcpConnection::connectDestroyed() {
    if (destroyed_.exchange(true)) return;

    cancelIdleTimer();  // 取消定时器，避免 EventLoop 持有 shared_ptr

    if (state_ == State::Connected) {
        setState(State::Disconnected);
        channel_->disableAll();
    }

    TcpConnectionPtr guardThis(shared_from_this());
    if (connectionCallback_) {
        connectionCallback_(guardThis);
    }

    // 在 Socket 关闭 fd 之前显式析构 Channel。
    // 这样即使将来调整成员顺序，也不会出现 "fd 已被复用，旧 Channel 才析构" 的隐患。
    channel_.reset();
}

void TcpConnection::handleRead() {
    if (destroyed_.load() || socket_.fd() < 0) return;

    resetIdleTimer();
    int savedErrno = 0;
    ssize_t n = inputBuffer_->readFd(socket_.fd(), &savedErrno);

    if (n > 0) {
        if (messageCallback_) {
            messageCallback_(shared_from_this(), inputBuffer_.get());
        }
    } else if (n == 0) {
        handleClose();
    } else {
        if (savedErrno != EAGAIN && savedErrno != EWOULDBLOCK && savedErrno != EINTR) {
            errno = savedErrno;
            handleError();
        }
    }
}

void TcpConnection::handleWrite() {
    if (state_ != State::Connected || destroyed_.load() || socket_.fd() < 0) return;

    if (channel_->isWriting()) {
        ssize_t n = write(socket_.fd(), outputBuffer_->peek(), outputBuffer_->readableBytes());

        if (n > 0) {
            outputBuffer_->retrieve(n);
            if (outputBuffer_->readableBytes() == 0) {
                channel_->disableWriting();
                if (state_ == State::Disconnecting) {
                    shutdownInLoop();
                }
            }
        } else if (n < 0) {
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                handleError();
            }
        }
    }
}

void TcpConnection::handleClose() {
    if (state_ == State::Disconnected || destroyed_.load()) return;

    cancelIdleTimer();  // 【优化】连接关闭时取消定时器
    setState(State::Disconnected);

    TcpConnectionPtr guardThis(shared_from_this());
    if (closeCallback_) {
        closeCallback_(guardThis);
    }
}

void TcpConnection::handleError() {
    if (errno == 0) {
        return;
    }

    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ||
        errno == EPIPE || errno == ECONNRESET || errno == EBADF || errno == ENOENT || errno == ENOTCONN) {
        handleClose();
        return;
    }

    perror("TcpConnection::handleError");
    handleClose();
}

void TcpConnection::send(const std::string& message) {
    if (state_ != State::Connected || destroyed_.load()) return;

    if (loop_->isInLoopThread()) {
        sendInLoop(message);
    } else {
        loop_->runInLoop([this, message]() { sendInLoop(message); });
    }
}

void TcpConnection::send(Buffer* buffer) {
    if (state_ != State::Connected || destroyed_.load()) return;

    if (loop_->isInLoopThread()) {
        sendInLoop(buffer);
    } else {
        // 跨线程：退化成 string 拷贝（安全兜底）
        std::string str = buffer->retrieveAsString(buffer->readableBytes());
        loop_->runInLoop([this, str]() mutable { sendInLoop(str); });
    }
}

void TcpConnection::sendInLoop(const std::string& message) {
    resetIdleTimer();
    if (state_ != State::Connected || destroyed_.load() || socket_.fd() < 0) return;

    ssize_t nwrote = 0;
    size_t remaining = message.size();
    bool faultError = false;

    if (!channel_->isWriting() && outputBuffer_->readableBytes() == 0) {
        nwrote = write(socket_.fd(), message.data(), message.size());
        if (nwrote >= 0) {
            remaining = message.size() - nwrote;
        } else {
            nwrote = 0;
            if (errno != EWOULDBLOCK) {
                if (errno == EPIPE || errno == ECONNRESET) {
                    faultError = true;
                }
            }
        }
    }

    if (!faultError && remaining > 0) {
        outputBuffer_->append(message.data() + nwrote, remaining);
        if (!channel_->isWriting()) {
            channel_->enableWriting();
        }
    }
}

// 【优化】直接从 Buffer 发送，避免 retrieveAsString 的 std::string 拷贝
void TcpConnection::sendInLoop(Buffer* buffer) {
    resetIdleTimer();
    if (state_ != State::Connected || destroyed_.load() || socket_.fd() < 0) return;

    ssize_t nwrote = 0;
    size_t readable = buffer->readableBytes();

    if (!channel_->isWriting() && outputBuffer_->readableBytes() == 0) {
        nwrote = write(socket_.fd(), buffer->peek(), readable);
        if (nwrote >= 0) {
            buffer->retrieve(nwrote);
            readable = buffer->readableBytes();
        } else {
            nwrote = 0;
            if (errno != EWOULDBLOCK) {
                if (errno == EPIPE || errno == ECONNRESET) {
                    handleError();
                    return;
                }
            }
        }
    }

    if (readable > 0) {
        outputBuffer_->append(buffer->peek(), readable);
        buffer->retrieveAll();
        if (!channel_->isWriting()) {
            channel_->enableWriting();
        }
    }
}

void TcpConnection::sendFile(int fileFd, off_t offset, size_t count) {
    if (state_ != State::Connected || destroyed_.load()) {
        ::close(fileFd);
        return;
    }
    if (loop_->isInLoopThread()) {
        sendFileInLoop(fileFd, offset, count);
    } else {
        loop_->runInLoop(std::bind(&TcpConnection::sendFileInLoop, this, fileFd, offset, count));
    }
}

void TcpConnection::sendFileInLoop(int fileFd, off_t offset, size_t count) {
    if (state_ != State::Connected || destroyed_.load() || socket_.fd() < 0) {
        ::close(fileFd);
        return;
    }

    resetIdleTimer();
    if (outputBuffer_->readableBytes() == 0) {
        off_t off = offset;
        ::sendfile(socket_.fd(), fileFd, &off, count);
    } else {
        char buf[65536];
        size_t remaining = count;
        off_t off = offset;
        while (remaining > 0) {
            ssize_t n = ::pread(fileFd, buf, sizeof(buf) < remaining ? sizeof(buf) : remaining, off);
            if (n <= 0) break;
            outputBuffer_->append(buf, static_cast<size_t>(n));
            off += n;
            remaining -= static_cast<size_t>(n);
        }
        if (!channel_->isWriting()) {
            channel_->enableWriting();
        }
    }
    ::close(fileFd);
}

void TcpConnection::resetIdleTimer() {
    // 记录本次 IO 活跃时间。
    // 为了避免高并发下频繁 cancel/add 定时器，我们不每次 IO 都刷新 timer，
    // 而是让已有的 timer 到期后再检查；如果连接仍活跃，就重新设置 timer。
    lastActiveTime_ = std::chrono::steady_clock::now();
    if (idleTimerId_ != 0) {
        return;
    }

    idleTimerId_ = loop_->runAfter(idleTimeoutSeconds_,
        [conn = shared_from_this()]() {
            if (!conn->connected()) {
                return;
            }
            auto now = std::chrono::steady_clock::now();
            if (now - conn->lastActiveTime_ >= std::chrono::seconds(conn->idleTimeoutSeconds_)) {
                conn->handleClose();
            } else {
                conn->idleTimerId_ = 0;
                conn->resetIdleTimer();
            }
        });
}

void TcpConnection::cancelIdleTimer() {
    if (idleTimerId_ != 0) {
        loop_->cancelTimer(idleTimerId_);
        idleTimerId_ = 0;
    }
}

void TcpConnection::shutdown() {
    if (state_ != State::Connected || destroyed_.load()) return;

    if (loop_->isInLoopThread()) {
        shutdownInLoop();
    } else {
        loop_->runInLoop(std::bind(&TcpConnection::shutdownInLoop, this));
    }
}

void TcpConnection::shutdownInLoop() {
    if (destroyed_.load() || socket_.fd() < 0) return;

    if (!channel_->isWriting()) {
        socket_.shutdownWrite();
    }
}
