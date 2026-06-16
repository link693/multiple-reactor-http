# multi-reactor-http

> 一个从零实现的 C++ 高并发 HTTP 服务器，基于 **Multiple Reactor + epoll + One Loop Per Thread** 架构，参考 [muduo](https://github.com/chenshuo/muduo) 设计思想。
>
> 主线程负责 accept，通过 Round Robin 将连接分发给多个 IO 子线程；每个子线程独立运行 epoll 事件循环，处理读写、HTTP 协议解析、业务路由和定时器管理。核心模块包括统一堆定时器（替代 per-connection timerfd）、双缓冲异步日志、sendfile 零拷贝静态文件传输和 RESTful JSON API。

## 技术亮点

| 模块          | 实现                                                            |
| ------------- | --------------------------------------------------------------- |
| **网络模型**  | Reactor + epoll（IO 多路复用）                                  |
| **线程模型**  | One Loop Per Thread，主线程 accept + Round Robin 负载均衡       |
| **HTTP 协议** | 状态机解析 HTTP/1.1，支持 Keep-Alive                            |
| **路由**      | 嵌套 `map<Method, unordered_map<path, handler>>`，O(1) 查找    |
| **静态文件**  | sendfile 零拷贝传输 + 路径遍历防护                              |
| **定时器**    | EventLoop 统一管理的最小堆定时器（替代 per-connection timerfd） |
| **日志**      | 双缓冲异步日志（1MB Buffer），支持日志级别、文件滚动            |
| **序列化**    | nlohmann/json                                                   |

## 项目结构

```
multiple-reactor-http/
├── app/
│   ├── main.cpp              # 业务入口（启动逻辑）
│   ├── RouterConfig.h        # 路由注册 + fallback 处理
│   └── UserService.h         # 内存 User 数据 + 表单/Query 解析工具
├── include/
│   ├── net/                  # 网络库底层
│   │   ├── EventLoop.h       # 事件循环（Reactor 核心）
│   │   ├── Channel.h         # fd + 回调封装
│   │   ├── Poller.h          # epoll 封装
│   │   ├── TcpConnection.h   # TCP 连接管理
│   │   ├── TcpServer.h       # TCP 服务器主类
│   │   └── Acceptor.h        # 监听 acceptor
│   ├── http/                 # HTTP 协议层
│   │   ├── HttpServer.h
│   │   ├── HttpContext.h     # 状态机解析器
│   │   ├── HttpRequest.h
│   │   ├── HttpResponse.h
│   │   ├── Router.h          # 路由表
│   │   └── StaticFileHandler.h
│   └── base/                 # 基础组件
│       ├── Buffer.h          # 应用层缓冲区
│       ├── EventLoopThread.h
│       ├── EventLoopThreadPool.h
│       ├── TimerQueue.h      # 最小堆定时器
│       └── AsyncLogger.h     # 异步日志
├── src/                      # 实现文件
├── third_party/
│   └── json.hpp              # nlohmann/json（单头文件）
├── www/                      # 静态文件目录（含 register.html）
└── CMakeLists.txt
```

## 编译与运行

```bash
cd multiple-reactor-http
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=Release ..
make -j4
./server
```

服务器默认监听 `0.0.0.0:8080`。

## 使用示例

```bash
# 首页
curl http://localhost:8080/

# 注册页面（浏览器访问）
# http://localhost:8080/register.html

# RESTful API：创建用户
curl -X POST http://localhost:8080/api/users -d "name=Tom&age=20"

# 查询用户列表
curl http://localhost:8080/api/users

# 查询单个用户
curl "http://localhost:8080/api/user?id=1"

# 更新用户
curl -X PUT http://localhost:8080/api/users -d "id=1&name=Jerry&age=25"

# 删除用户
curl -X DELETE http://localhost:8080/api/users -d "id=1"

# 静态文件
curl http://localhost:8080/index.html
```

## 压测数据

使用 [wrk](https://github.com/wg/wrk) 测试本机 loopback（Release 模式，4 IO 线程，100 连接）：

| 接口              | QPS     | 说明              |
| ----------------- | ------- | ----------------- |
| `/` 首页          | **86K** | fallback HTML     |
| `/api/users` GET  | **73K** | 内存 map 查询     |
| `/api/users` POST | **54K** | 内存 map 写入     |
| `/register.html`  | **10K** | sendfile 静态文件 |

```bash
# 压测命令示例
wrk -t4 -c100 -d10s http://localhost:8080/
```

## 核心设计详解

### 1. Reactor + One Loop Per Thread

- **EventLoop**：事件循环核心，管理 Poller（epoll），运行 `epoll_wait` 并分发事件到 Channel 回调
- **Channel**：封装 `fd + events + callbacks`，相当于 epoll_event 的面向对象版本
- **Poller**：epoll_create / epoll_ctl / epoll_wait 的 C++ 封装
- **TcpConnection**：封装一条 TCP 连接的生命周期，管理读写 Buffer 和状态机

### 2. 多线程负载均衡

```
Main Thread (Accept Loop)
    │
    ├── accept(connfd)
    ├── Round Robin 选择 IO Thread
    ├── runInLoop → 投递到子线程
    │
    └── IO Thread 0/1/2/3: epoll_ctl(ADD) → 处理读写
```

### 3. 统一堆定时器（替代 timerfd）

原版每个连接创建一个 `timerfd`，高并发下 fd 消耗巨大。优化后：

- EventLoop 内部维护 `std::set` 最小堆，按过期时间排序
- `epoll_wait` 的超时参数 = 最近定时器到期时间
- 省去了大量文件描述符和 `timerfd_settime` 系统调用
- Keep-Alive 采用"记录活跃时间 + 到期检查"策略，避免频繁 cancel/add

### 4. 双缓冲异步日志

- **前端**：两个 1MB Buffer（current + next）轮换，全程加锁但 99% 时间只有 `memcpy`
- **交换**：Buffer 满时 `push_back` + 指针交换，O(1) 复杂度
- **后端**：独立线程批量 `swap` 队列，攒够一批 `write()` 到文件，附带丢弃策略（>25 个 Buffer）防止 OOM
- **增强**：支持日志级别过滤、按 64MB 文件大小滚动

### 5. HTTP 协议解析

采用**状态机**处理 TCP 粘包：

```
ExpectRequestLine → ExpectHeaders → ExpectBody → GotAll
```

### 6. 零拷贝优化

- **发送端**：`send(Buffer*)` 直接从 Buffer 内存指针 `write()`，避免 `retrieveAsString` 的内存拷贝
- **静态文件**：`sendfile()` 直接将内核页缓存发送到 socket，不经过用户态

## 后续优化方向

- [ ] **读写锁优化**：用 `std::shared_mutex` 替换 `g_usersMutex`，提升 `/api/users` 读多写少场景性能
- [ ] **HTTP gzip 压缩**：减少文本响应传输体积
- [ ] **对象池**：复用 `TcpConnection` / `FixedBuffer`，降低高并发下 `new/delete` 开销

## 技术栈

- C++17
- Linux epoll
- CMake
- nlohmann/json
- wrk（压测）

## 参考

设计思路和 [muduo](https://github.com/chenshuo/muduo) 网络库对齐，做了简化。
