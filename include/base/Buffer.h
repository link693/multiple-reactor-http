#pragma once
#include <vector>
#include <string>
#include <string.h>   // C 风格字符串操作（memmem）
#include <cstring>    // C++ 风格内存操作（memcpy）
#include <cassert>    // 断言（调试时检查逻辑）
#include <unistd.h>   // UNIX 标准 IO（readv）
#include <sys/uio.h>  // 分散读/聚集写（readv/writev）

// 应用层缓冲区：解决 TCP 粘包/拆包问题，支持 HTTP 协议解析
class Buffer {
public:
    // 预留 8 字节头部空间（Cheap Prepend）：用于后续添加 HTTP 长度字段等
    static const size_t kCheapPrepend = 8;
    // 初始可写空间：1KB，可根据业务调整（静态资源服务器需要更大）
    static const size_t kInitialSize = 1024;
    
    Buffer();  // 构造时分配 8+1024 字节，读写指针初始在位置 8
    
    // 返回各区域大小（用于调试和容量判断）
    size_t readableBytes() const;       // 未读数据（业务数据）
    size_t writableBytes() const;       // 尾部剩余可写空间
    size_t prependableBytes() const;    // 头部已读空间（可腾挪回收）
    
    // 数据指针（核心接口，零拷贝设计）
    const char* peek() const;       // 未读数据起始（只读访问）
    char* beginWrite();              // 可写区域起始（用于 readv 直接写入）
    const char* beginWrite() const;  // const 版本（用于边界检查）
    
    // HTTP 协议关键：查找 \r\n（头部结束标志）
    // memmem 比 std::search 快，专门用于查找子串
    const char* findCRLF() const;
    
    // 取出数据：构造 string（拷贝）并移动读指针（消费数据）
    std::string retrieveAsString(size_t len);
    void retrieve(size_t len);       // 仅移动指针（配合 peek 零拷贝）
    void retrieveAll();              // 复位指针（回收空间，避免无限增长）
    
    // 追加数据：自动扩容或腾挪空间
    void append(const char* data, size_t len);
    void append(const std::string& str);
    void ensureWritableBytes(size_t len);  // 内部调用 makeSpace
    
    // 从 fd 读取：使用 readv 分散读优化（避免一次读不完时的数据拷贝），先写后读
    // 返回读取字节数，savedErrno 传出错误码供上层判断 EAGAIN
    ssize_t readFd(int fd, int* savedErrno);

private:
    // vector 底层指针（内部使用，外部不应直接调用）
    char* begin();
    const char* begin() const;
    
    // 腾挪或扩容：将未读数据移到预留区后，腾出尾部空间
    // 优先腾挪（避免内存分配），不够再扩容（vector 自动 2 倍增长）
    void makeSpace(size_t len);
    
    std::vector<char> buffer_;  // 底层存储，RAII 自动管理内存
    size_t readerIndex_;        // 读指针（未读数据起始）
    size_t writerIndex_;        // 写指针（可写区域起始）
};



// 内存布局示意图（初始状态）：
    // [0-7] 预留区 | [8] reader=writer | [8-1032] 可写区
    // 写入 100 字节后：
    // [0-7] 预留区 | [8-108] 未读数据 | [108] writer | [108-1032] 可写区
    // 读取 50 字节后：
    // [0-7] 预留区 | [8-58] 已读（可回收） | [58-108] 未读 | [108] writer
    // 再次写入 200 字节（空间不够）：
    // makeSpace 将 [58-108] 移到 [8-58]，腾出尾部空间，避免扩容