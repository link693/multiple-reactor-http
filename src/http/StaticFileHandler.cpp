#include "StaticFileHandler.h"
#include "TcpConnection.h"
#include "Buffer.h"
#include "HttpResponse.h"
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <limits.h>    // PATH_MAX
#include <stdlib.h>    // realpath
#include <string.h>    // strncmp, strlen
#include <string>
#include <unordered_map>

// 取文件扩展名（最后一个 . 开始）
static std::string getExtension(const std::string& path) {
    size_t pos = path.rfind('.');
    if (pos == std::string::npos) {
        return "";
    }
    return path.substr(pos);
}

std::string StaticFileHandler::getContentType(const std::string& path) {
    std::string ext = getExtension(path);
    if (ext == ".html") return "text/html";
    if (ext == ".css")  return "text/css";
    if (ext == ".js")   return "application/javascript";
    if (ext == ".png")  return "image/png";
    if (ext == ".jpg" || ext == ".jpeg") return "image/jpeg";
    if (ext == ".json") return "application/json";
    if (ext == ".ico")  return "image/x-icon";
    if (ext == ".svg")  return "image/svg+xml";
    if (ext == ".txt")  return "text/plain";
    return "application/octet-stream";
}

// 检查 realPath 是否以 rootRealPath 为前缀，并且后面是 '/' 或 '\0'
static bool isPathUnderRoot(const char* rootRealPath, const char* realPath) {
    size_t rootLen = strlen(rootRealPath);
    // 去掉 rootRealPath 末尾可能存在的 '/'，避免重复判断
    while (rootLen > 1 && rootRealPath[rootLen - 1] == '/') {
        --rootLen;
    }

    if (strncmp(realPath, rootRealPath, rootLen) != 0) {
        return false;
    }

    // realPath 等于 rootRealPath，或者 realPath 在 rootRealPath 之后是 '/'
    char nextChar = realPath[rootLen];
    return nextChar == '/' || nextChar == '\0';
}

// 缓存 rootDir 的 realpath。每个 IO 线程独立缓存，避免竞争。
// rootDir 在运行期间通常不变，缓存非常有效。
static const char* getCachedRootRealPath(const std::string& rootDir) {
    static thread_local std::unordered_map<std::string, std::string> cache;
    auto it = cache.find(rootDir);
    if (it != cache.end()) {
        return it->second.c_str();
    }

    char realRoot[PATH_MAX];
    if (realpath(rootDir.c_str(), realRoot) == nullptr) {
        return nullptr;
    }

    cache[rootDir] = realRoot;
    return cache[rootDir].c_str();
}

bool StaticFileHandler::serve(const HttpRequest& req, const TcpConnectionPtr& conn,
                              const std::string& rootDir) {
    if (req.method() != HttpRequest::Method::Get)
        return false;

    // 没有目录索引功能，直接访问根路径返回 false，让 fallback 处理
    if (req.path() == "/")
        return false;

    // 拼接请求路径
    std::string path = rootDir + req.path();

    // 严格路径遍历防护：用 realpath 规范化后检查是否在 rootDir 下
    const char* realRoot = getCachedRootRealPath(rootDir);
    if (realRoot == nullptr)
        return false;

    char realPath[PATH_MAX];
    if (realpath(path.c_str(), realPath) == nullptr)
        return false;

    if (!isPathUnderRoot(realRoot, realPath))
        return false;

    struct stat st;
    if (::stat(path.c_str(), &st) < 0 || !S_ISREG(st.st_mode))
        return false;

    int fileFd = ::open(path.c_str(), O_RDONLY);
    if (fileFd < 0)
        return false;

    HttpResponse response(false);
    response.setStatusCode(HttpResponse::HttpStatusCode::Ok);
    response.setStatusMessage("OK");
    response.setContentType(getContentType(path));
    response.addHeader("Content-Length", std::to_string(st.st_size));

    // 直接从 Buffer 发送响应头，避免 retrieveAsString 的拷贝
    Buffer buf;
    response.appendToBuffer(&buf);
    conn->send(&buf);

    // 零拷贝发送文件内容
    conn->sendFile(fileFd, 0, static_cast<size_t>(st.st_size));
    return true;
}
