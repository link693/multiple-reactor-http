#include "HttpServer.h"
#include "HttpContext.h"
#include "Buffer.h"
#include "AsyncLogger.h"

HttpServer::HttpServer(EventLoop* loop, int port)
    : loop_(loop), 
      server_(loop, port)  // 初始化 TcpServer
{
    // 绑定 TcpServer 的回调到 HttpServer 的方法
    server_.setConnectionCallback(
        std::bind(&HttpServer::onConnection, this, std::placeholders::_1));
    server_.setMessageCallback(
        std::bind(&HttpServer::onMessage, this, std::placeholders::_1, std::placeholders::_2));
}

HttpServer::~HttpServer() = default;

void HttpServer::start() {
    server_.start();
}

// 连接状态变化回调（可用于日志或统计在线人数）
void HttpServer::onConnection(const TcpConnectionPtr& conn) {
    if (conn->connected()) {
        // 新连接：创建 HttpContext 上下文，绑定到 TcpConnection
        conn->setContext(HttpContext());
    } else {
        // 连接关闭：如果有未完成的请求，返回 400（客户端可能已关闭读端，但尽量通知）
        HttpContext* context = std::any_cast<HttpContext>(&conn->getMutableContext());
        if (context && !context->gotAll()) {
            conn->send("HTTP/1.1 400 Bad Request\r\n\r\n");
        }
    }
}

// 收到数据回调：解析 HTTP 请求
void HttpServer::onMessage(const TcpConnectionPtr& conn, Buffer* buf) {
    // 获取 HttpContext（每个连接一个，存储在 TcpConnection 的 context_ 中）
    HttpContext* context = std::any_cast<HttpContext>(&conn->getMutableContext());
    
    if (!context) {
        conn->setContext(HttpContext());
        context = std::any_cast<HttpContext>(&conn->getMutableContext());
    }

    // 循环解析，处理粘包：一个 Buffer 可能包含多个 HTTP 请求
    while (buf->readableBytes() > 0) {
        if (!context->parseRequest(buf, 0)) {
            conn->send("HTTP/1.1 400 Bad Request\r\n\r\n");
            conn->shutdown();
            return;
        }

        if (context->gotAll()) {
            onRequest(conn, context->request());
            context->reset();
        } else {
            break; // 当前请求数据不完整，等待下一次可读事件
        }
    }
}

// 处理完整 HTTP 请求
void HttpServer::onRequest(const TcpConnectionPtr& conn, const HttpRequest& req) {
    LOG_INFO("[DEBUG] onRequest path=%s method=%d", req.path().c_str(), static_cast<int>(req.method()));
    // 获取请求
    const std::string& connection = req.getHeader("Connection");
    bool close = (connection == "close") ||
                 (req.version() == HttpRequest::Version::Http10 && connection != "Keep-Alive");
    
    HttpResponse response(close);
    bool handled = false;

    // 1. 先尝试路由匹配（动态 API 优先级最高）
    handled = router_.route(req, &response);

    // 2. 路由未命中，尝试静态文件（sendfile 零拷贝）
    bool isStatic = false;
    if (!handled && !staticDir_.empty()) {
        isStatic = StaticFileHandler::serve(req, conn, staticDir_);
        if (isStatic) handled = true;
    }

    // 3. 仍未命中，回退全局回调
    if (!handled && httpCallback_) {
        httpCallback_(req, &response);
        handled = true;
    }

    // 4. 仍未命中，返回 404
    if (!handled) {
        response.setStatusCode(HttpResponse::HttpStatusCode::NotFound);
        response.setStatusMessage("Not Found");
        response.setCloseConnection(true);
    }

    // 静态文件响应自己发送了头部和 body，不需要再序列化
    if (!isStatic) {
        Buffer buf;
        response.appendToBuffer(&buf);
        conn->send(&buf);  // 直接从 Buffer 发送，避免 retrieveAsString 拷贝
    }

    // 如果要求关闭连接，调用 shutdown
    if (response.closeConnection()) {
        conn->shutdown();
    }
}