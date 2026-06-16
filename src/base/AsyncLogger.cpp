#include "AsyncLogger.h"
#include <cstring>
#include <chrono>
#include <cassert>
#include <ctime>
#include <cstdio>

void FixedBuffer::append(const char* buf, size_t len) {
    // 调用方必须保证空间足够；如果不够，这里直接丢弃，避免越界
    if (avail() >= len) {
        memcpy(cur_, buf, len);
        cur_ += len;
    }
}

AsyncLogger* AsyncLogger::instance() {
    static AsyncLogger logger;
    return &logger;
}

AsyncLogger::AsyncLogger()
    : currentBuffer_(new FixedBuffer()),
      nextBuffer_(new FixedBuffer()) {}

AsyncLogger::~AsyncLogger() {
    if (running_.load()) {
        stop();
    }
}

void AsyncLogger::start(const std::string& filename) {
    filename_ = filename;
    running_ = true;
    thread_ = std::thread(&AsyncLogger::threadFunc, this);
}

void AsyncLogger::stop() {
    // 1. 把当前 buffer 推进 buffers_，避免未写盘的日志丢失
    flush();

    // 2. 通知后端线程退出
    {
        std::lock_guard<std::mutex> lock(mutex_);
        running_ = false;
    }
    cond_.notify_one();

    // 3. 等待后端线程结束
    if (thread_.joinable()) {
        thread_.join();
    }
}

void AsyncLogger::append(const char* data, size_t len) {
    if (len == 0) {
        return;
    }

    // 大日志不适合写入普通日志，直接丢弃并告警
    if (len >= kLargeBufferSize) {
        fprintf(stderr, "[WARN] Single log too large, dropped %zu bytes\n", len);
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (currentBuffer_->avail() >= len) {
        // 最常见情况：当前 buffer 装得下，直接 memcpy
        currentBuffer_->append(data, len);
    } else {
        buffers_.push_back(std::move(currentBuffer_));
        if (nextBuffer_) {
            currentBuffer_ = std::move(nextBuffer_);
        } else {
            currentBuffer_.reset(new FixedBuffer());
        }
        currentBuffer_->append(data, len);
        cond_.notify_one();
    }
}

void AsyncLogger::flush() {
    std::lock_guard<std::mutex> lock(mutex_);

    // 当前 buffer 有内容就推入队列，让后端写盘
    // 即使 buffers_ 为空，这里也会 notify，让后端立即处理
    if (currentBuffer_->length() > 0) {
        buffers_.push_back(std::move(currentBuffer_));
        if (nextBuffer_) {
            currentBuffer_ = std::move(nextBuffer_);
        } else {
            currentBuffer_.reset(new FixedBuffer());
        }
    }
    cond_.notify_one();
}

std::string AsyncLogger::getRollFilename() const {
    time_t now = time(nullptr);
    struct tm tm_info;
    localtime_r(&now, &tm_info);
    char buf[64];
    strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm_info);
    return filename_ + "_" + buf;
}

void AsyncLogger::rollFile(std::ofstream& ofs) {
    if (!ofs.is_open()) {
        return;
    }

    // 先刷盘，再关闭
    ofs.flush();
    ofs.close();

    // rename 为 server.log_20260615_194415
    std::string rolledName = getRollFilename();
    std::remove(rolledName.c_str());  // 同名先删除
    if (std::rename(filename_.c_str(), rolledName.c_str()) != 0) {
        fprintf(stderr, "[WARN] Failed to roll log file %s -> %s\n",
                filename_.c_str(), rolledName.c_str());
    }

    // 重新打开新的日志文件
    ofs.open(filename_, std::ios::app);
    if (!ofs.is_open()) {
        fprintf(stderr, "[FATAL] Failed to reopen log file %s\n", filename_.c_str());
    }
}

void AsyncLogger::threadFunc() {
    // 以追加模式打开日志文件
    std::ofstream ofs(filename_, std::ios::app);
    if (!ofs.is_open()) {
        fprintf(stderr, "[FATAL] Failed to open log file %s\n", filename_.c_str());
        return;
    }

    // 后端自己持有两个空 buffer，swap 时补给前端
    BufferPtr newBuffer1(new FixedBuffer());
    BufferPtr newBuffer2(new FixedBuffer());
    BufferVector buffersToWrite;

    // 日志文件滚动阈值：64MB
    const size_t kRollSize = 64 * 1024 * 1024;
    size_t writtenBytes = 0;

    while (running_) {
        // ========== 阶段 1：等待并 swap 前端 buffer ==========
        {
            std::unique_lock<std::mutex> lock(mutex_);

            // predicate wait：
            // - buffers_ 非空时被唤醒：有日志要处理
            // - running_ 为 false 时被唤醒：stop() 要求退出
            // - 1 秒超时：即使没日志也周期性醒来刷盘
            cond_.wait_for(lock, std::chrono::seconds(1),
                           [this] { return !running_ || !buffers_.empty(); });

            if (!running_) {
                break;
            }

            // 把整个 buffers_ 队列换走，避免持有锁期间写盘
            buffersToWrite.swap(buffers_);
            // 把当前 buffer 也拿走（即使没满），这样前端拿到的是干净 buffer
            buffersToWrite.push_back(std::move(currentBuffer_));

            // 补给前端两个空 buffer
            currentBuffer_ = std::move(newBuffer1);
            if (!nextBuffer_) {
                nextBuffer_ = std::move(newBuffer2);
            }
        }

        // ========== 阶段 2：保护机制，防止后端太慢导致内存爆掉 ==========
        // 如果一次 swap 拿到超过 25 个 buffer，说明前端写得比后端快很多。
        // 丢弃最老的 buffer，只保留最新的 2 个，避免内存无限增长。
        if (buffersToWrite.size() > 25) {
            char warnBuf[256];
            snprintf(warnBuf, sizeof(warnBuf),
                     "[WARN] Dropped %zu log buffers, backend too slow\n",
                     buffersToWrite.size() - 2);
            fputs(warnBuf, stderr);
            ofs.write(warnBuf, strlen(warnBuf));
            buffersToWrite.erase(buffersToWrite.begin(), buffersToWrite.end() - 2);
        }

        // ========== 阶段 3：批量写盘 ==========
        for (const auto& buffer : buffersToWrite) {
            if (buffer->length() > 0) {
                ofs.write(buffer->data(), buffer->length());
                writtenBytes += buffer->length();
            }
        }
        ofs.flush();

        // ========== 阶段 4：按文件大小滚动 ==========
        if (writtenBytes >= kRollSize) {
            rollFile(ofs);
            writtenBytes = 0;
        }

        // ========== 阶段 5：回收空 buffer，减少 new/delete ==========
        // 一次 swap 后，buffersToWrite 里的 buffer 都已经是空的。
        // 我们只需要回收 2 个补给前端的 newBuffer1/newBuffer2，
        // 多余的由 unique_ptr 自动释放。
        if (buffersToWrite.size() > 2) {
            buffersToWrite.resize(2);
        }
        if (!newBuffer1) {
            assert(!buffersToWrite.empty());
            newBuffer1 = std::move(buffersToWrite.back());
            buffersToWrite.pop_back();
            newBuffer1->reset();
        }
        if (!newBuffer2 && !buffersToWrite.empty()) {
            newBuffer2 = std::move(buffersToWrite.back());
            buffersToWrite.pop_back();
            newBuffer2->reset();
        }
    }

    // ========== 阶段 6：退出前写尽剩余日志 ==========
    // stop() 调用 flush() 会把 currentBuffer_ 推进 buffers_，
    // 这里要把 buffers_ 和 currentBuffer_ 都拿出来写盘，防止丢失。
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (currentBuffer_->length() > 0) {
            buffersToWrite.push_back(std::move(currentBuffer_));
        }
        for (auto& buf : buffers_) {
            buffersToWrite.push_back(std::move(buf));
        }
        buffers_.clear();
    }

    for (const auto& buffer : buffersToWrite) {
        if (buffer->length() > 0) {
            ofs.write(buffer->data(), buffer->length());
        }
    }
    ofs.flush();
}
