#pragma once
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <cstdio>
#include <cstdarg>
#include <fstream>

// 单个固定缓冲区的大小。1MB 是内存占用和 swap 频率的折中：
// - 太小（如 4KB）：日志量大时前端频繁 push buffer，后端频繁唤醒，批量效果差
// - 太大（如 4MB）：内存占用高，且程序刚启动时可能很久不刷盘
// - 1MB：HTTP 服务器场景下通常够用，1 秒内写满的概率不高，又能保持较好的批量写盘效果
const size_t kLargeBufferSize = 1 * 1024 * 1024;

// 日志级别，数值越小级别越低（越详细）
// 用法：setLogLevel(INFO) 表示只输出 INFO 及以上级别，DEBUG 被过滤掉
enum class LogLevel {
    DEBUG = 0,
    INFO,
    WARN,
    ERROR,
    FATAL,
    NUM_LOG_LEVELS
};

// 固定大小的连续内存缓冲区，线程不安全，调用方负责加锁
// 布局：[data_ ... cur_ ... end_]
// - data_ 到 cur_：已写入数据
// - cur_ 到 end_：剩余可用空间
class FixedBuffer {
public:
    FixedBuffer() : cur_(data_) {}

    // 追加 len 字节到缓冲区末尾
    // 调用方必须保证 avail() >= len，否则本次追加无效（静默丢弃）
    void append(const char* buf, size_t len);

    // 缓冲区首地址 / 当前长度 / 剩余空间 / 重置为空
    const char* data() const { return data_; }
    size_t length() const { return cur_ - data_; }
    size_t avail() const { return end() - cur_; }
    void reset() { cur_ = data_; }

private:
    const char* end() const { return data_ + sizeof(data_); }
    char data_[kLargeBufferSize];
    char* cur_;
};

/**
 * AsyncLogger - 双缓冲异步日志（参考 Muduo 设计）
 *
 * 核心思想：
 * 1. 前端（业务线程）只把日志写入内存 buffer，避免磁盘 IO 阻塞业务
 * 2. 后端（单独线程）批量将 buffer 写入磁盘，减少系统调用次数
 * 3. 使用 current/next 两个 buffer 轮换，保证前端始终有 buffer 可写
 * 4. 后端回收写过的空 buffer，减少 new/delete 次数
 *
 * 写入流程：
 * 1. 业务线程调用 LOG_INFO/LOG_ERROR 等宏
 * 2. 宏内部用栈上 4KB buffer 格式化日志，然后调用 append()
 * 3. append() 把日志写入 currentBuffer_
 * 4. currentBuffer_ 满时，push 到 buffers_ 队列，nextBuffer_ 顶上，notify 后端
 * 5. 后端线程醒来，swap 走整个 buffers_，批量 fwrite 到文件
 *
 * 大日志处理：
 * - LOG_xxx 宏的栈 buffer 只有 4KB，超长会截断，适合普通日志
 * - 单条日志 >= 1MB 会被直接丢弃（大日志应单独存储，不应该写进普通日志）
 */
class AsyncLogger {
public:
    static AsyncLogger* instance();

    // 启动日志后端线程，filename 为日志文件路径
    void start(const std::string& filename);

    // 停止后端线程，会先把队列和当前 buffer 全部写盘后再退出
    void stop();

    // 追加一条日志到缓冲区（线程安全）
    // len >= kLargeBufferSize 的日志会被丢弃并打印 stderr 警告
    void append(const char* data, size_t len);

    // 手动把当前 buffer 推给后端并唤醒写盘
    // 注意：flush 只是把 currentBuffer_ 推进 buffers_，不等待后端实际写盘完成
    void flush();

    // 设置 / 获取当前日志级别
    void setLogLevel(LogLevel level) { logLevel_.store(level); }
    LogLevel logLevel() const { return logLevel_.load(); }

private:
    AsyncLogger();
    ~AsyncLogger();

    // 后端线程主循环：等待、swap、写盘、回收 buffer、滚动日志
    void threadFunc();

    // 生成滚动后的文件名：filename_YYYYMMDD_HHMMSS
    std::string getRollFilename() const;

    // 关闭当前文件，rename 为带时间戳的文件，再打开新的当前文件
    void rollFile(std::ofstream& ofs);

    using BufferPtr = std::unique_ptr<FixedBuffer>;
    using BufferVector = std::vector<BufferPtr>;

    std::atomic<bool> running_{false};  // 后端线程运行标志
    std::string filename_;              // 当前日志文件路径
    std::thread thread_;                // 后端写盘线程
    std::mutex mutex_;                  // 保护前端数据结构
    std::condition_variable cond_;      // 唤醒后端线程

    std::atomic<LogLevel> logLevel_{LogLevel::INFO};  // 当前日志级别

    // 前端数据结构（受 mutex_ 保护）
    BufferPtr currentBuffer_;   // 当前业务线程正在写入的 buffer
    BufferPtr nextBuffer_;      // 预备 buffer，current 满时顶上
    BufferVector buffers_;      // 已满等待后端写盘的 buffer 队列
};

// 日志宏实现。使用 printf 风格，避免 std::string 动态分配。
// 内部 4KB 栈 buffer，超长会自动截断。
// 记录超大内容，直接调用 AsyncLogger::instance()->append()。
#define LOG_IMPL(level, prefix, fmt, ...) \
    do { \
        if (AsyncLogger::instance() && AsyncLogger::instance()->logLevel() <= level) { \
            char _log_buf[4096]; \
            int _log_len = snprintf(_log_buf, sizeof(_log_buf), prefix fmt "\n", ##__VA_ARGS__); \
            if (_log_len > 0) { \
                /* snprintf 返回值可能大于 sizeof(_log_buf)，实际只写入前 sizeof-1 字节 */ \
                size_t _log_actual = std::min(static_cast<size_t>(_log_len), sizeof(_log_buf) - 1); \
                AsyncLogger::instance()->append(_log_buf, _log_actual); \
            } \
        } \
    } while(0)

#define LOG_DEBUG(fmt, ...) LOG_IMPL(LogLevel::DEBUG, "[DEBUG] ", fmt, ##__VA_ARGS__)
#define LOG_INFO(fmt, ...)  LOG_IMPL(LogLevel::INFO,  "[INFO] ",  fmt, ##__VA_ARGS__)
#define LOG_WARN(fmt, ...)  LOG_IMPL(LogLevel::WARN,  "[WARN] ",  fmt, ##__VA_ARGS__)
#define LOG_ERROR(fmt, ...) LOG_IMPL(LogLevel::ERROR, "[ERROR] ", fmt, ##__VA_ARGS__)
#define LOG_FATAL(fmt, ...) LOG_IMPL(LogLevel::FATAL, "[FATAL] ", fmt, ##__VA_ARGS__)
