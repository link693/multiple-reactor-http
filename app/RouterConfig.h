#pragma once
#include "HttpRequest.h"
#include "HttpResponse.h"
#include "Router.h"
#include "AsyncLogger.h"
#include "UserService.h"

inline void OnFallbackRequest(const HttpRequest& req, HttpResponse* resp) {
    if (req.path() == "/") {
        resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
        resp->setStatusMessage("OK");
        resp->setContentType("text/html");
        resp->setBody(
            "<html><body>"
            "<h1>multi-reactor-http</h1>"
            "<p>Try: <code>curl http://localhost:8080/api/users</code></p>"
            "</body></html>"
        );
    } else {
        resp->setStatusCode(HttpResponse::HttpStatusCode::NotFound);
        resp->setStatusMessage("Not Found");
        resp->setCloseConnection(true);
        resp->setBody("<html><body><h1>404 Not Found</h1></body></html>");
    }
}

inline void RegisterRoutes(Router& router) {
    // GET /api/users -> 列表
    router.GET("/api/users", [](const HttpRequest& req, HttpResponse* resp) {
        std::lock_guard<std::mutex> lock(g_usersMutex);
        json arr = json::array();
        for (const auto& pair : g_users) {
            json j;
            j["id"] = pair.second.id;
            j["name"] = pair.second.name;
            j["age"] = pair.second.age;
            arr.push_back(j);
        }
        resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
        resp->setContentType("application/json");
        resp->setBody(arr.dump());
    });

    // GET /api/user?id=1 -> 查单个
    router.GET("/api/user", [](const HttpRequest& req, HttpResponse* resp) {
        auto params = parseQuery(req.query());
        if (params.find("id") == params.end()) {
            LOG_ERROR("GET /api/user: missing id parameter");
            resp->setStatusCode(HttpResponse::HttpStatusCode::BadRequest);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "missing id"}}.dump());
            return;
        }

        int id = std::stoi(params["id"]);
        std::lock_guard<std::mutex> lock(g_usersMutex);
        auto it = g_users.find(id);
        if (it != g_users.end()) {
            json j;
            j["id"] = it->second.id;
            j["name"] = it->second.name;
            j["age"] = it->second.age;
            resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
            resp->setContentType("application/json");
            resp->setBody(j.dump());
        } else {
            LOG_ERROR("GET /api/user: user not found, id=%s", params["id"].c_str());
            resp->setStatusCode(HttpResponse::HttpStatusCode::NotFound);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "user not found"}}.dump());
        }
    });

    // POST /api/users -> 创建
    router.POST("/api/users", [](const HttpRequest& req, HttpResponse* resp) {
        auto form = parseFormBody(req.body());
        if (form.find("name") == form.end() || form.find("age") == form.end()) {
            LOG_ERROR("POST /api/users: missing name or age");
            resp->setStatusCode(HttpResponse::HttpStatusCode::BadRequest);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "missing name or age"}}.dump());
            return;
        }

        User u;
        u.id = g_nextUserId.fetch_add(1);
        u.name = form["name"];
        u.age = std::stoi(form["age"]);

        {
            std::lock_guard<std::mutex> lock(g_usersMutex);
            g_users[u.id] = u;
        }

        json j;
        j["id"] = u.id;
        j["name"] = u.name;
        j["age"] = u.age;
        resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
        resp->setContentType("application/json");
        resp->setBody(j.dump());
    });

    // PUT /api/users -> 更新
    router.PUT("/api/users", [](const HttpRequest& req, HttpResponse* resp) {
        auto form = parseFormBody(req.body());
        if (form.find("id") == form.end()) {
            LOG_ERROR("PUT /api/users: missing id");
            resp->setStatusCode(HttpResponse::HttpStatusCode::BadRequest);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "missing id"}}.dump());
            return;
        }

        int id = std::stoi(form["id"]);
        std::lock_guard<std::mutex> lock(g_usersMutex);
        auto it = g_users.find(id);
        if (it == g_users.end()) {
            LOG_ERROR("PUT /api/users: user not found, id=%s", form["id"].c_str());
            resp->setStatusCode(HttpResponse::HttpStatusCode::NotFound);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "user not found"}}.dump());
            return;
        }

        if (form.find("name") != form.end()) it->second.name = form["name"];
        if (form.find("age") != form.end()) it->second.age = std::stoi(form["age"]);

        json j;
        j["id"] = it->second.id;
        j["name"] = it->second.name;
        j["age"] = it->second.age;
        resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
        resp->setContentType("application/json");
        resp->setBody(j.dump());
    });

    // DELETE /api/users -> 删除
    router.DELETE("/api/users", [](const HttpRequest& req, HttpResponse* resp) {
        auto form = parseFormBody(req.body());
        if (form.find("id") == form.end()) {
            LOG_ERROR("DELETE /api/users: missing id");
            resp->setStatusCode(HttpResponse::HttpStatusCode::BadRequest);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "missing id"}}.dump());
            return;
        }

        int id = std::stoi(form["id"]);
        std::lock_guard<std::mutex> lock(g_usersMutex);
        if (g_users.erase(id)) {
            resp->setStatusCode(HttpResponse::HttpStatusCode::Ok);
            resp->setContentType("application/json");
            resp->setBody(json{{"code", 0}, {"msg", "deleted"}}.dump());
        } else {
            LOG_ERROR("DELETE /api/users: user not found, id=%s", form["id"].c_str());
            resp->setStatusCode(HttpResponse::HttpStatusCode::NotFound);
            resp->setContentType("application/json");
            resp->setBody(json{{"error", "user not found"}}.dump());
        }
    });
}
