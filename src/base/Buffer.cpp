#include "Buffer.h"

// 构造：分配 8+1024 字节，读写指针都从 8 开始（保留预留区）
Buffer::Buffer() 
    : buffer_(kCheapPrepend + kInitialSize),
      readerIndex_(kCheapPrepend),
      writerIndex_(kCheapPrepend) {}

// 未读数据 = 写指针 - 读指针（写指针永远 >= 读指针）
size_t Buffer::readableBytes() const { 
    return writerIndex_ - readerIndex_; 
}

// 可写空间 = 总大小 - 写指针
size_t Buffer::writableBytes() const { 
    return buffer_.size() - writerIndex_; 
}

// 可回收空间 = 读指针 - 0（实际为 CheapPrepend 到 readerIndex_）
size_t Buffer::prependableBytes() const { 
    return readerIndex_; 
}

// 未读数据起始地址 = 缓冲区起始 + 读指针偏移
const char* Buffer::peek() const { 
    return begin() + readerIndex_; 
}

// 可写区域起始（非 const 版本，供 readv 写入）
char* Buffer::beginWrite() { 
    return begin() + writerIndex_; 
}

// const 版本（供 const 成员函数做边界检查）
const char* Buffer::beginWrite() const { 
    return begin() + writerIndex_; 
}

// 查找 \r\n：使用 memmem（Linux 优化，比循环查找快）
// 返回 nullptr 表示没找到（HTTP 头部未完整到达）
const char* Buffer::findCRLF() const {
    const void* crlf = memmem(peek(), readableBytes(), "\r\n", 2);
    return static_cast<const char*>(crlf);
}

// 取出 len 字节：构造 string（拷贝数据）并从缓冲区消费掉
std::string Buffer::retrieveAsString(size_t len) {
    assert(len <= readableBytes());  // 不能取超过可读的数据
    std::string result(peek(), len);  // 从 peek() 位置拷贝 len 字节
    retrieve(len);                     // 移动读指针（消费）
    return result;
}

// 仅移动读指针（消费数据）：部分消费或全部消费
void Buffer::retrieve(size_t len) {
    assert(len <= readableBytes());
    if (len < readableBytes()) {
        readerIndex_ += len;  // 部分消费，指针前移
    } else {
        retrieveAll();        // 全读完了，复位指针（节省内存，避免无限增长）
    }
}

// 复位指针：当 Buffer 读完时调用，回到初始状态
// capacity 保留（之前扩容的容量不释放），但 size 回到 8
void Buffer::retrieveAll() {
    readerIndex_ = kCheapPrepend;
    writerIndex_ = kCheapPrepend;
}

// 追加数据：确保空间够，然后 memcpy，最后移动写指针
void Buffer::append(const char* data, size_t len) {
    ensureWritableBytes(len);           // 不够就扩/挪
    memcpy(beginWrite(), data, len);    // 拷贝到可写区域
    writerIndex_ += len;                // 移动写指针
}

void Buffer::append(const std::string& str) {
    append(str.data(), str.size());
}

// 确保可写空间：优先腾挪（回收 reader 前的碎片），不够再扩容
void Buffer::ensureWritableBytes(size_t len) {
    if (writableBytes() < len) makeSpace(len);
}

/**
 * readFd - 从 socket 读取数据到 buffer（核心优化点）
 * 
 * 优化策略：使用 readv 分散读（Scatter Read）
 * - 第一块：直接写入 vector 的 writable 区域（零拷贝，不经过临时 buffer）
 * - 第二块：如果 vector 剩余空间 < 64KB，多余数据先读到栈上临时数组
 * 
 * 优势：避免一次 recv 不够时，需要 memcpy 临时 buffer 到 vector
 * 典型场景：vector 剩 100 字节，来了 1000 字节数据
 *   - 传统做法：先读到临时数组 1000 字节，再 memcpy 到 vector（触发扩容）
 *   - readv 做法：100 字节直接到 vector，900 字节到栈数组，再 append（一次系统调用）
 */
ssize_t Buffer::readFd(int fd, int* savedErrno) {
    char extrabuf[65536];  // 栈上 64KB 临时缓冲（Linux 默认栈 8MB，安全）
    struct iovec vec[2];   // 分散读：两块内存
    
    const size_t writable = writableBytes();
    
    // 第一块：vector 的剩余空间（直接写入，零拷贝）
    vec[0].iov_base = beginWrite();
    vec[0].iov_len = writable;
    
    // 第二块：栈空间（如果 vector 空间小，用这块接多余数据）
    vec[1].iov_base = extrabuf;
    vec[1].iov_len = sizeof(extrabuf);
    
    // 如果 writable > 64KB，只用第一块；否则两块都用
    const int iovcnt = (writable < sizeof(extrabuf)) ? 2 : 1;
    
    // readv：原子读取到多个缓冲区（一次系统调用，减少用户态/内核态切换）
    const ssize_t n = readv(fd, vec, iovcnt);
    
    if (n < 0) {
        *savedErrno = errno;  // 传出错误码（EAGAIN/EINTR 等）
    } else if (static_cast<size_t>(n) <= writable) {
        // 全部写到 vector 里了，直接移动 writer
        writerIndex_ += n;
    } else {
        // 栈缓冲也用上了（读的数据超过 vector 剩余空间）
        writerIndex_ = buffer_.size();  // vector 先写满
        append(extrabuf, n - writable);  // 剩余部分追加到尾部（会触发扩容）
    }
    return n;
}

// vector 底层数据指针（内部使用）
char* Buffer::begin() { 
    return &*buffer_.begin();  // &buffer_[0] 的安全写法
}

const char* Buffer::begin() const { 
    return &*buffer_.begin(); 
}

/**
 * makeSpace - 腾挪或扩容（Buffer 核心逻辑）
 * 
 * 策略 1（优先）：腾挪
 * - 条件：碎片空间(reader前) + 尾部空间 >= len + 8
 * - 操作：memmove 将未读数据 [reader, writer) 移到 [8, 8+readable)
 * - 优点：避免向系统申请新内存（减少内存碎片和系统调用）
 * 
 * 策略 2（后备）：扩容
 * - 条件：腾挪后空间仍不够
 * - 操作：vector::resize（内部会重新分配内存并拷贝数据，通常 2 倍增长）
 * - 缺点：一次内存分配 + 数据拷贝，但后续写入快
 */
void Buffer::makeSpace(size_t len) {
    // 碎片空间 + 尾部空间 是否足够（还要保留 8 字节预留空间）
    if (writableBytes() + prependableBytes() < len + kCheapPrepend) {
        // 不够：扩容（vector 内部会重新分配内存并拷贝数据）
        buffer_.resize(writerIndex_ + len);
    } else {
        // 够：把未读数据 [reader, writer) 向前移到 [8, 8+readable)
        size_t readable = readableBytes();
        // memmove 支持内存重叠（向前移动安全，memcpy 不支持重叠）
        memmove(begin() + kCheapPrepend, begin() + readerIndex_, readable);
        
        readerIndex_ = kCheapPrepend;                  // 读指针回到 8
        writerIndex_ = readerIndex_ + readable;        // 写指针 = 8 + 未读长度
        // 现在尾部空间 = buffer_.size() - writerIndex_，足够写 len 字节
    }
}