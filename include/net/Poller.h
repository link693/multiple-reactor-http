#pragma once
#include <vector>
#include <map>
#include <sys/epoll.h>

class Channel;

/**
 * Poller - epoll 的 C++ 封装（IO多路复用层）
 * 
 * 职责：
 * 1. 管理 epoll 实例（epollfd_）
 * 2. 维护 fd -> Channel* 的映射（channels_），用于快速查找
 * 3. 封装 epoll_ctl（增删改 Channel）和 epoll_wait（等待事件）
 * 
 * 注意：Poller 只应该被 EventLoop 使用（Has-A 关系），不直接暴露给业务层
 */
class Poller {
public:
    Poller();       // epoll_create
    ~Poller();
    
    // epoll_ctl
    // 增删改 Channel 到 epoll 监听集合
    void updateChannel(Channel* channel);   // 根据 events_ 决定 ADD/MOD/DEL
    void removeChannel(Channel* channel);   // 彻底删除（通常由 Channel 析构时调用）
    
    // epoll_wait
    // 核心：阻塞等待事件，返回活跃 Channel 列表给 EventLoop 处理
    // timeoutMs：-1 表示无限等待，0 表示立即返回（非阻塞轮询），正数表示毫秒超时
    void poll(std::vector<Channel*>& activeChannels, int timeoutMs);

private:
    int epollfd_;                               // epoll_ctl
    std::vector<struct epoll_event> events_;    // 所有的事件集合(channel)，在里面找就绪channel
    std::map<int, Channel*> channels_;          // fd -> Channel 映射
};