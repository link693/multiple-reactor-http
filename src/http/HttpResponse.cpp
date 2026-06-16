#include "HttpResponse.h"
#include "Buffer.h"
#include <stdio.h>

void HttpResponse::appendToBuffer(Buffer* output) const {
    char buf[32];
    // 状态行：HTTP/1.1 200 OK\r\n
    snprintf(buf, sizeof(buf), "HTTP/1.1 %d ", static_cast<int>(statusCode_));
    output->append(buf);
    output->append(statusMessage_);
    output->append("\r\n");

    // Connection 头部（HTTP/1.1 默认 Keep-Alive，除非显式关闭）
    // 检查用户是否已自定义 Content-Length（如 sendfile 场景）
    bool hasContentLength = headers_.find("Content-Length") != headers_.end();
    if (closeConnection_) {
        output->append("Connection: close\r\n");
    } else {
        // 非关闭模式，发送 Content-Length 以便客户端知道 body 长度
        // 如果用户已手动设置（如静态文件），避免重复输出
        if (!hasContentLength) {
            snprintf(buf, sizeof(buf), "Content-Length: %zd\r\n", body_.size());
            output->append(buf);
        }
        output->append("Connection: Keep-Alive\r\n");
    }

    // 其他头部字段
    for (const auto& header : headers_) {
        output->append(header.first);
        output->append(": ");
        output->append(header.second);
        output->append("\r\n");
    }

    // 空行分隔头部和 body
    output->append("\r\n");
    // body 内容
    output->append(body_);
}