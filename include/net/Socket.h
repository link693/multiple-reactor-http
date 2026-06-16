#pragma once
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
#include <cstdio>
#include <cstdlib>

class Socket {
public:
    explicit Socket(int fd) : fd_(fd) {}
    ~Socket() { if (fd_ >= 0) ::close(fd_); }

    Socket(const Socket&) = delete;
    Socket& operator=(const Socket&) = delete;

    Socket(Socket&& other) : fd_(other.fd_) { other.fd_ = -1; }
    Socket& operator=(Socket&& other) {
        if (this != &other) {
            if (fd_ >= 0) ::close(fd_);
            fd_ = other.fd_;
            other.fd_ = -1;
        }
        return *this;
    }

    int fd() const { return fd_; }

    void setNonBlockingAndCloseOnExec() {
        int flags = ::fcntl(fd_, F_GETFL, 0);
        ::fcntl(fd_, F_SETFL, flags | O_NONBLOCK);
        flags = ::fcntl(fd_, F_GETFD, 0);
        ::fcntl(fd_, F_SETFD, flags | FD_CLOEXEC);
    }

    void setReuseAddr(bool on) {
        int opt = on ? 1 : 0;
        ::setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    }

    void bindAddress(const sockaddr_in& addr) {
        if (::bind(fd_, reinterpret_cast<const struct sockaddr*>(&addr), sizeof(addr)) < 0) {
            perror("bind");
            exit(1);
        }
    }

    void listen() {
        if (::listen(fd_, SOMAXCONN) < 0) {
            perror("listen");
            exit(1);
        }
    }

    int accept(sockaddr_in* addr) {
        socklen_t len = sizeof(*addr);
        return ::accept4(fd_, reinterpret_cast<struct sockaddr*>(addr), &len,
                         SOCK_NONBLOCK | SOCK_CLOEXEC);
    }

    void shutdownWrite() {
        if (fd_ >= 0) ::shutdown(fd_, SHUT_WR);
    }

private:
    int fd_;
};
