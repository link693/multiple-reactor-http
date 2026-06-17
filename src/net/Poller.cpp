#include "Poller.h"
#include "Channel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <sys/epoll.h>
#include <unistd.h>

// 构造：创建 epoll 实例，预分配 events_ 数组（减少动态分配）
// epoll_create
Poller::Poller() : epollfd_(epoll_create1(EPOLL_CLOEXEC)), events_(1024){
    if (epollfd_ < 0){
        perror("epoll_create1 error");  // 创建失败
        exit(1);
    }
}

// 析构：关闭 epoll 实例（内核自动清理关联的所有 fd 监听）
Poller::~Poller() {
    close(epollfd_);
}

// epoll_ctl
/**
 * updateChannel - 同步 Channel 状态到 epoll 内核
 * 
 * 逻辑：
 * 1. 构造 epoll_event：events（关心的事件），data.ptr（存 Channel* 以便回调时识别）
 * 2. 如果 fd 不在 channels_ 映射中：EPOLL_CTL_ADD（新增监听）
 * 3. 如果在：检查是否 events_=0（EPOLL_CTL_DEL 删除），否则 EPOLL_CTL_MOD（修改）
 */
 // epoll内核获取channel的event
void Poller::updateChannel(Channel* channel) {
    if (!channel || channel->fd() < 0) {  // 【新增】无效 fd 直接返回
        return;
    }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = channel->events();          // 获取 channel 的事件
    ev.data.ptr = channel;                   // 存 channel 的指针

    int fd = channel->fd();
    auto it = channels_.find(fd);
    if (it == channels_.end()) {
        // 新增fd,要 EPOLL_CTL_ADD
        if (epoll_ctl(epollfd_, EPOLL_CTL_ADD, fd, &ev) < 0) {
            perror("EPOLL_CTL_ADD");
            return;
        }
        channels_[fd] = channel;
        
    } else {
        // 存在fd,检查是否要删除或修改
        if (channel->isNoneEvent()) {
            // 删除
            epoll_ctl(epollfd_, EPOLL_CTL_DEL, fd, nullptr);
            channels_.erase(it);
        } else {
            // 修改
            epoll_ctl(epollfd_, EPOLL_CTL_MOD, fd, &ev);
        }
    }
}

// epoll_ctl
// 从 epoll 和映射表彻底删除（通常 Channel 析构前调用）
void Poller::removeChannel(Channel* channel) {
    if (!channel || channel->fd() < 0) {  // 无效 fd 直接返回
        return;
    }

    int fd = channel->fd();
    auto it = channels_.find(fd);
    // 关键：必须确认 map 中记录的 Channel 确实是当前对象，才能删除。
    // 否则 fd 被复用后，旧 Channel 析构会误删新 Channel，导致新连接事件丢失。
    if (it != channels_.end() && it->second == channel)
    {
        if (::epoll_ctl(epollfd_, EPOLL_CTL_DEL, fd, nullptr) < 0) {
            // ENOENT 表示已经被删过，可忽略
            if (errno != ENOENT) {
                perror("Poller::removeChannel epoll_ctl DEL");
            }
        }
        channels_.erase(it);
    }
}

// epoll_wait
/**
 * poll - 阻塞等待事件（Reactor 核心等待点）
 * 
 * 流程：
 * 1. 调用 epoll_wait，阻塞直到有事件或超时
 * 2. 遍历返回的事件，通过 data.ptr 取出 Channel 指针
 * 3. 设置 Channel 的 revents_（实际发生的事件）
 * 4. 加入 activeChannels 列表，供 EventLoop 分发
 * 5. 如果事件数填满数组，扩容（2倍）以备下次
 */
void Poller::poll(std::vector<Channel*>& activeChannels, int timeoutMs) {
    // 把获取的event写入events_
    int numEvents = epoll_wait(epollfd_, events_.data(), static_cast<int>(events_.size()), timeoutMs);

    if (numEvents > 0) {
        for (int i = 0; i < numEvents; ++i) {
            Channel* channel = static_cast<Channel*>(events_[i].data.ptr);
            
            // 空指针检查
            if (channel == nullptr) {
                continue;
            }
            
            // 验证channel是否仍在管理范围内（防止悬空指针）
            int fd = channel->fd();
            auto it = channels_.find(fd);
            if (it == channels_.end() || it->second != channel) {
                // Channel已被移除或替换，跳过此事件
                continue;
            }
            
            channel->setRevents(events_[i].events);
            activeChannels.push_back(channel);
        }
        
        // 如果这次事件数等于数组大小，说明可能还有更多，扩容避免下次不够
        if (static_cast<size_t>(numEvents) == events_.size()) {
            events_.resize(events_.size() * 2);
        }

    } else if (numEvents == 0) {
        // 超时

    } else {
        // numEvents < 0：错误
        if (errno != EINTR) {
            // EINTR（信号中断）是正常现象，比如 Ctrl+C 发送的 SIGINT
            // 其他错误才打印
            perror("Poller::poll epoll_wait");
        }
        
    }
}