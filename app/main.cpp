#include "HttpServer.h"
#include "EventLoop.h"
#include "AsyncLogger.h"
#include "RouterConfig.h"

int main() {
    AsyncLogger::instance()->start("server.log");
    LOG_INFO("AsyncLogger started, logging to server.log");

    EventLoop loop;
    HttpServer server(&loop, 8080);
    server.setStaticDir("www");
    server.setThreadNum(4);

    RegisterRoutes(server.router());
    server.setHttpCallback(OnFallbackRequest);

    LOG_INFO("RESTful HTTP Server starting on port 8080");

    server.start();
    loop.loop();

    LOG_INFO("Server shutting down, flushing logs...");
    AsyncLogger::instance()->stop();
    return 0;
}
