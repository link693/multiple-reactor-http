#pragma once
#include "TcpServer.h"
#include "HttpRequest.h"
#include "HttpResponse.h"
#include "Router.h"
#include "StaticFileHandler.h"
#include <functional>

/**
 * HttpServer - 基于 TcpServer 的 HTTP 服务器
 * 职责：管理 TCP 连接，解析 HTTP 请求，调用业务回调，构造 HTTP 响应
 * 使用方式：设置 httpCallback，在回调中根据 request 构造 response
 */
class HttpServer {
public:
    // HTTP 业务回调：根据请求构造响应
    // 参数：request（解析后的请求），response（需要填充的响应对象）
    using HttpCallback = std::function<void(const HttpRequest&, HttpResponse*)>;

    // 设置回调
    HttpServer(EventLoop* loop, int port);
    ~HttpServer();

    // 设置 HTTP 业务回调（必须设置，否则返回 404）
    void setHttpCallback(const HttpCallback& cb) { httpCallback_ = cb; }

    // 获取路由表（用于注册路由）
    Router& router() { return router_; }

    // 设置静态文件根目录（启用 sendfile 零拷贝）
    void setStaticDir(const std::string& dir) { staticDir_ = dir; }

    // 设置 IO 线程数（转发给 TcpServer）
    void setThreadNum(int num) { server_.setThreadNum(num); }

    void start();  // 启动服务器

private:
    // TCP 层回调：新连接建立/断开
    void onConnection(const TcpConnectionPtr& conn);
    // TCP 层回调：收到数据（可能是完整或不完整的 HTTP 请求）
    void onMessage(const TcpConnectionPtr& conn, Buffer* buf);
    // 处理单个 HTTP 请求（构造响应并发送）
    void onRequest(const TcpConnectionPtr& conn, const HttpRequest& req);

    EventLoop* loop_;           // 主 EventLoop
    TcpServer server_;          // TCP 服务器
    HttpCallback httpCallback_; // 全局 fallback 回调
    Router router_;             // 路由表
    std::string staticDir_;     // 静态文件根目录
};