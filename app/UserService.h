#pragma once
#include <string>
#include <map>
#include <mutex>
#include <atomic>
#include "third_party/json.hpp"

using json = nlohmann::json;

struct User {
    int id;
    std::string name;
    int age;
};

inline std::map<int, User> g_users;
inline std::mutex g_usersMutex;
inline std::atomic<int> g_nextUserId{1};

inline std::map<std::string, std::string> parseFormBody(const std::string& body) {
    std::map<std::string, std::string> result;
    size_t start = 0;
    while (start < body.size()) {
        size_t eq = body.find('=', start);
        if (eq == std::string::npos) break;
        size_t amp = body.find('&', eq);
        if (amp == std::string::npos) amp = body.size();
        result[body.substr(start, eq - start)] = body.substr(eq + 1, amp - eq - 1);
        start = amp + 1;
    }
    return result;
}

inline std::map<std::string, std::string> parseQuery(const std::string& query) {
    std::map<std::string, std::string> result;
    size_t start = 0;
    if (!query.empty() && query[0] == '?') start = 1;
    while (start < query.size()) {
        size_t eq = query.find('=', start);
        if (eq == std::string::npos) break;
        size_t amp = query.find('&', eq);
        if (amp == std::string::npos) amp = query.size();
        result[query.substr(start, eq - start)] = query.substr(eq + 1, amp - eq - 1);
        start = amp + 1;
    }
    return result;
}
