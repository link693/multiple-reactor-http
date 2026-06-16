#include "Acceptor.h"
#include "EventLoop.h"
#include "Channel.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <cstring>
#include <unistd.h>
#include <errno.h>

Acceptor::Acceptor(EventLoop* loop, uint16_t port)
    : loop_(loop),
      listenSocket_(::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_TCP)),
      listening_(false) 
{
    if (listenSocket_.fd() < 0) {
        perror("socket error");
        exit(1);
    }

    listenSocket_.setReuseAddr(true);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = INADDR_ANY;
    listenSocket_.bindAddress(addr);

    listenChannel_ = std::make_unique<Channel>(loop, listenSocket_.fd());
    listenChannel_->setReadCallback(std::bind(&Acceptor::handleRead, this));
}

Acceptor::~Acceptor() = default;

void Acceptor::listen() {
    listenSocket_.listen();
    listening_ = true;
    listenChannel_->enableReading();
}

void Acceptor::handleRead() {
    struct sockaddr_in clientAddr;

    while (true) {
        int connfd = listenSocket_.accept(&clientAddr);

        if (connfd >= 0) {
            if (newConnCallback_) {
                newConnCallback_(connfd);
            } else {
                ::close(connfd);
            }
        } else {
            int savedErrno = errno;
            if (savedErrno == EAGAIN || savedErrno == EWOULDBLOCK) {
                break;
            } else if (savedErrno == EINTR) {
                continue;
            } else {
                perror("accept4");
                break;
            }
        }
    }
}
