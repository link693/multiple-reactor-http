#include "HttpContext.h"
#include "Buffer.h"
#include <algorithm>
#include <cctype>

// 解析请求行：GET /path?query HTTP/1.1
bool HttpContext::processRequestLine(const char* begin, const char* end) {
    bool succeed = false;
    const char* start = begin;

    // 1. 找方法（GET/POST...）
    const char* space = std::find(start, end, ' ');
    if (space != end && request_.setMethod(start, space)) {
        start = space + 1;

        // 2. 找 URI（路径 + 可选查询参数）
        space = std::find(start, end, ' ');
        if (space != end) {
            const char* question = std::find(start, space, '?');
            if (question != space) {
                request_.setPath(start, question);
                request_.setQuery(question, space);
            } else {
                request_.setPath(start, space);
            }

            // 3. 找版本：HTTP/1.0 或 HTTP/1.1
            start = space + 1;
            succeed = (end - start == 8 && std::equal(start, end - 1, "HTTP/1."));
            if (succeed) {
                if (*(end - 1) == '1')
                    request_.setVersion(HttpRequest::Version::Http11);
                else if (*(end - 1) == '0')
                    request_.setVersion(HttpRequest::Version::Http10);
                else
                    succeed = false;
            }
        }
    }
    return succeed;
}

// 解析一行 header：Key: Value
bool HttpContext::processHeaderLine(const char* begin, const char* end) {
    const char* colon = std::find(begin, end, ':');
    if (colon == end) {
        // 没有冒号，不是合法的 header 行
        return false;
    }
    request_.addHeader(begin, colon, end);
    return true;
}

// 处理空行（\r\n\r\n），根据 Content-Length 决定下一步状态
bool HttpContext::processEmptyLine() {
    const std::string contentLenStr = request_.getHeader("Content-Length");

    // 没有 Content-Length：表示没有 body
    if (contentLenStr.empty()) {
        state_ = HttpRequestParseState::GotAll;
        return true;
    }

    // 检查是否全为数字
    for (char ch : contentLenStr) {
        if (!std::isdigit(static_cast<unsigned char>(ch))) {
            return false;  // 非法 Content-Length
        }
    }

    // 解析长度
    try {
        size_t contentLen = std::stoull(contentLenStr);
        if (contentLen == 0) {
            state_ = HttpRequestParseState::GotAll;
        } else {
            contentLength_ = contentLen;
            state_ = HttpRequestParseState::ExpectBody;
        }
        return true;
    } catch (...) {
        return false;  // 解析失败（溢出等）
    }
}

// 处理 body：读取 Content-Length 指定长度的数据
bool HttpContext::processBody(Buffer* buf) {
    size_t contentLength = contentLength_;
    if (buf->readableBytes() >= contentLength) {
        request_.setBody(buf->retrieveAsString(contentLength));
        state_ = HttpRequestParseState::GotAll;
        return true;
    }
    // body 数据未完整到达，等待更多数据
    return true;
}

// 主解析函数：从 Buffer 解析 HTTP 请求
bool HttpContext::parseRequest(Buffer* buf, int) {
    bool ok = true;
    bool hasMore = true;

    while (hasMore) {
        if (state_ == HttpRequestParseState::ExpectRequestLine) {
            const char* crlf = buf->findCRLF();
            if (crlf) {
                ok = processRequestLine(buf->peek(), crlf);
                if (ok) {
                    buf->retrieve(crlf - buf->peek() + 2);
                    state_ = HttpRequestParseState::ExpectHeaders;
                } else {
                    hasMore = false;
                }
            } else {
                hasMore = false;  // 数据不完整
            }
        } else if (state_ == HttpRequestParseState::ExpectHeaders) {
            const char* crlf = buf->findCRLF();
            if (crlf) {
                const char* begin = buf->peek();
                if (begin == crlf) {
                    // 空行，头部结束
                    ok = processEmptyLine();
                    if (!ok) {
                        hasMore = false;
                    }
                } else {
                    // 普通 header 行
                    ok = processHeaderLine(begin, crlf);
                    if (!ok) {
                        hasMore = false;
                    }
                }
                buf->retrieve(crlf - begin + 2);
            } else {
                hasMore = false;  // 头部未完整到达
            }
        } else if (state_ == HttpRequestParseState::ExpectBody) {
            ok = processBody(buf);
            if (!ok || state_ == HttpRequestParseState::GotAll) {
                hasMore = false;
            }
        }

        // 解析完成或出错，退出循环
        if (state_ == HttpRequestParseState::GotAll || !ok) {
            break;
        }
    }

    return ok;
}
