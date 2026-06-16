#pragma once
#include <string>
#include <map>
#include <algorithm>

/**
 * HttpRequest - HTTP 请求封装
 * 存储：请求方法、URL、版本、头部字段、请求体
 * 解析：由 HttpContext 填充数据
 */
class HttpRequest {
public:
    // HTTP 方法枚举
    enum class Method { Invalid, Get, Post, Put, Delete, Head };
    // HTTP 版本枚举
    enum class Version { Unknown, Http10, Http11 };

    HttpRequest() : method_(Method::Invalid), version_(Version::Unknown) {}

    // Setter 方法（由 HttpContext 解析时调用）
    void setVersion(Version v) { version_ = v; }
    // 获取 HTTP 版本
    Version version() const { return version_; }
    
    // 解析请求行 "GET /index.html HTTP/1.1"
    // start=方法起始, end=方法结束, 根据字符串设置 method_
    bool setMethod(const char* start, const char* end) {
        std::string m(start, end);
        if (m == "GET") method_ = Method::Get;
        else if (m == "POST") method_ = Method::Post;
        else if (m == "PUT") method_ = Method::Put;
        else if (m == "DELETE") method_ = Method::Delete;
        else if (m == "HEAD") method_ = Method::Head;
        else method_ = Method::Invalid;
        return method_ != Method::Invalid;
    }
    // 获取请求方法
    Method method() const { return method_; }
    // 获取请求方法的字符串
    const char* methodString() const {
        const char* result = "UNKNOWN";
        switch(method_) {
            case Method::Get: result = "GET"; break;
            case Method::Post: result = "POST"; break;
            case Method::Put: result = "PUT"; break;
            case Method::Delete: result = "DELETE"; break;
            case Method::Head: result = "HEAD"; break;
            default: break;
        }
        return result;
    }


    // 设置请求路径（不含查询参数）
    void setPath(const char* start, const char* end) { 
        path_.assign(start, end); 
    }
    // 获取请求路径
    const std::string& path() const { return path_; }


    // 设置查询字符串（?key=value&...）
    void setQuery(const char* start, const char* end) { 
        query_.assign(start, end); 
    }
    // 获取查询字符串
    const std::string& query() const { return query_; }


    // 添加头部字段（解析时调用）
    void addHeader(const char* start, const char* colon, const char* end) {
        std::string field(start, colon);
        // 头部字段名转小写，实现大小写不敏感比较
        std::transform(field.begin(), field.end(), field.begin(),
                       [](unsigned char c){ return std::tolower(c); });
        ++colon;
        // 跳过空格
        while (colon < end && isspace(*colon)) ++colon;
        std::string value(colon, end);
        // 去掉尾部空格
        while (!value.empty() && isspace(value[value.size()-1])) 
            value.resize(value.size()-1);
        headers_[field] = value;
    }
    // 获取指定头部（field 大小写不敏感）
    std::string getHeader(const std::string& field) const {
        std::string lowerField(field);
        std::transform(lowerField.begin(), lowerField.end(), lowerField.begin(),
                       [](unsigned char c){ return std::tolower(c); });
        auto it = headers_.find(lowerField);
        return it != headers_.end() ? it->second : "";
    }
    // 获取头部
    const std::map<std::string, std::string>& headers() const { 
        return headers_; 
    }


    // 设置body
    void setBody(const std::string& body) { body_ = body; }
    // 获取body
    const std::string& body() const { return body_; }

    
    // 交换http
    void swap(HttpRequest& that) {
        std::swap(method_, that.method_);
        std::swap(version_, that.version_);
        path_.swap(that.path_);
        query_.swap(that.query_);
        headers_.swap(that.headers_);
        body_.swap(that.body_);
    }

private:
    Method method_;           // GET/POST/...
    Version version_;         // HTTP/1.0 或 1.1
    std::string path_;        // 请求路径（如 /index.html）
    std::string query_;       // 查询字符串（如 ?id=123）
    std::map<std::string, std::string> headers_;  // 头部键值对
    std::string body_;        // 请求体（POST 数据）
};