#pragma once
#include "HttpRequest.h"
#include "HttpResponse.h"
#include <functional>
#include <string>
#include <unordered_map>
#include <map>

/**
 * Router - RESTful 风格路由表（方法B：嵌套 Map 结构）
 * 
 * 设计：外层 std::map<Method, 内层表>，内层 std::unordered_map<path, handler>
 * - 外层用 map：HTTP 方法数量极少(<10)，log(n) 可忽略，且 enum class 可直接比较
 * - 内层用 unordered_map：路径数量可能很多，O(1) 精确匹配
 * 
 * 线程安全：由调用方保证（在 EventLoop 线程内使用，无需加锁）
 */
class Router {
public:
    using Handler = std::function<void(const HttpRequest&, HttpResponse*)>;

    // ========== 通用注册接口 ==========
    void addRoute(HttpRequest::Method method, const std::string& path, Handler handler) {
        routes_[method][path] = std::move(handler);
    }

    // ========== 快捷方式（保持原来习惯） ==========
    void GET(const std::string& path, Handler handler) {
        addRoute(HttpRequest::Method::Get, path, std::move(handler));
    }
    void POST(const std::string& path, Handler handler) {
        addRoute(HttpRequest::Method::Post, path, std::move(handler));
    }
    void PUT(const std::string& path, Handler handler) {
        addRoute(HttpRequest::Method::Put, path, std::move(handler));
    }
    void DELETE(const std::string& path, Handler handler) {
        addRoute(HttpRequest::Method::Delete, path, std::move(handler));
    }
    void HEAD(const std::string& path, Handler handler) {
        addRoute(HttpRequest::Method::Head, path, std::move(handler));
    }

    // ========== 路由匹配并执行 ==========
    // 返回 true 表示匹配成功，false 表示未匹配
    bool route(const HttpRequest& req, HttpResponse* resp) const {
        // 第一层：按 HTTP 方法找到对应的路由表
        auto it_method = routes_.find(req.method());
        if (it_method == routes_.end()) {
            return false;  // 没有这个 HTTP 方法的任何路由
        }

        // 第二层：在方法对应的路由表中精确匹配路径
        auto it_path = it_method->second.find(req.path());
        if (it_path != it_method->second.end()) {
            it_path->second(req, resp);  // 调用处理函数
            return true;
        }
        return false;
    }

private:
    // 外层 map: Method -> 内层路由表
    // 内层 unordered_map: path -> handler
    std::map<HttpRequest::Method, std::unordered_map<std::string, Handler>> routes_;
};
