#pragma once
#include <string>
#include <map>

class Buffer;

/**
 * HttpResponse - HTTP 响应封装
 * 构造响应后，通过 appendToBuffer 写入 Buffer 发送给客户端
 */
class HttpResponse {
public:
    // 常用状态码
    enum class HttpStatusCode {
        Unknown = 0,
        Ok = 200,
        MovedPermanently = 301,
        BadRequest = 400,
        NotFound = 404,
    };

    // close 表示是否关闭连接（HTTP/1.0 默认关闭，1.1 默认保持）
    explicit HttpResponse(bool close)
        : statusCode_(HttpStatusCode::Unknown), closeConnection_(close) {}

    // 设置状态码
    void setStatusCode(HttpStatusCode code) { statusCode_ = code; }
    // 设置状态信息
    void setStatusMessage(const std::string& message) { 
        statusMessage_ = message; 
    }
    
    // 设置是否关闭连接（影响 Connection: close/Keep-Alive 头部）
    void setCloseConnection(bool on) { closeConnection_ = on; }
    bool closeConnection() const { return closeConnection_; }

    // 设置 Content-Type（如 text/html, application/json）
    void setContentType(const std::string& contentType) {
        addHeader("Content-Type", contentType);
    }

    // 向响应头加内容
    void addHeader(const std::string& key, const std::string& value) {
        headers_[key] = value;
    }

    // 向实体加内容
    void setBody(const std::string& body) { body_ = body; }

    // 将响应序列化到 Buffer（最终通过 TcpConnection 发送）
    void appendToBuffer(Buffer* output) const;

private:
    std::map<std::string, std::string> headers_;  // 响应头部
    HttpStatusCode statusCode_;                   // 状态码（200, 404...）
    std::string statusMessage_;                   // 状态消息（OK, Not Found...）
    bool closeConnection_;                        // 是否关闭连接
    std::string body_;                            // 响应体（HTML/JSON...）
};