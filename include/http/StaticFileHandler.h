#pragma once
#include "HttpRequest.h"
#include <memory>
#include <string>

class TcpConnection;
using TcpConnectionPtr = std::shared_ptr<TcpConnection>;

/**
 * StaticFileHandler - 静态文件服务 + sendfile 零拷贝
 * 仅处理 GET 请求，自动根据后缀设置 Content-Type
 */
class StaticFileHandler {
public:
    // 尝试服务静态文件，返回 true 表示命中并发送
    static bool serve(const HttpRequest& req, const TcpConnectionPtr& conn,
                      const std::string& rootDir);

private:
    static std::string getContentType(const std::string& path);
};
