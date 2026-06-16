#pragma once
#include "HttpRequest.h"

class Buffer;

/**
 * HttpContext - HTTP 协议解析器（状态机）
 * 处理 TCP 粘包：Buffer 中可能包含多个 HTTP 请求或不完整请求
 * 状态流转：ExpectRequestLine -> ExpectHeaders -> ExpectBody -> GotAll
 */
class HttpContext {
public:
    // 解析状态
    enum class HttpRequestParseState {
        ExpectRequestLine,   // 正在解析请求行（GET / HTTP/1.1）
        ExpectHeaders,       // 正在解析头部（Host: xxx）
        ExpectBody,          // 正在解析 body（POST 数据）
        GotAll,              // 解析完成，可以处理请求
    };

    HttpContext() : state_(HttpRequestParseState::ExpectRequestLine), contentLength_(0) {}

    // 尝试从 Buffer 解析 HTTP 请求
    // 返回 true 表示解析成功（可能解析了部分或全部）
    // 返回 false 表示解析错误（格式错误）
    bool parseRequest(Buffer* buf, int receiveTime);

    // 是否解析完成
    bool gotAll() const { return state_ == HttpRequestParseState::GotAll; }

    // 重置状态机（处理完一个请求后调用，准备解析下一个）
    void reset() {
        state_ = HttpRequestParseState::ExpectRequestLine;
        contentLength_ = 0;
        HttpRequest dummy;
        request_.swap(dummy);
    }

    // 获取请求对象
    const HttpRequest& request() const { return request_; }
    HttpRequest& request() { return request_; }

private:
    // 解析请求行：GET /path?query HTTP/1.1
    bool processRequestLine(const char* begin, const char* end);

    // 解析一行 header：Key: Value
    bool processHeaderLine(const char* begin, const char* end);

    // 处理空行（\r\n\r\n），根据 Content-Length 决定下一步状态
    // 返回 true 成功，false 表示 Content-Length 非法
    bool processEmptyLine();

    // 处理 body
    bool processBody(Buffer* buf);

    HttpRequestParseState state_;  // 当前解析状态
    HttpRequest request_;          // 正在构建的请求对象
    size_t contentLength_;         // 期望读取的 body 长度
};
