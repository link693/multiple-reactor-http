cmake_minimum_required(VERSION 3.10)
project(multiple-reactor-http)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 添加头文件搜索路径
include_directories(
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/include/base
    ${CMAKE_SOURCE_DIR}/include/net
    ${CMAKE_SOURCE_DIR}/include/http
    ${CMAKE_SOURCE_DIR}/app
    ${CMAKE_SOURCE_DIR}/third_party
)

# 源文件列表
set(SOURCES
    app/main.cpp
    src/base/Buffer.cpp
    src/base/AsyncLogger.cpp
    src/base/EventLoopThread.cpp
    src/base/EventLoopThreadPool.cpp
    src/base/TimerQueue.cpp
    src/net/Acceptor.cpp
    src/net/Channel.cpp
    src/net/EventLoop.cpp
    src/net/Poller.cpp
    src/net/TcpServer.cpp
    src/net/TcpConnection.cpp
    src/http/HttpResponse.cpp
    src/http/HttpContext.cpp
    src/http/HttpServer.cpp
    src/http/StaticFileHandler.cpp
)

add_executable(server ${SOURCES})

# 链接 pthread
target_link_libraries(server pthread)

# 构建后自动创建 build/www -> 项目根目录 www 的软链接，
# 确保从 build 目录运行 ./server 时能正确找到静态文件。
add_custom_command(TARGET server POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E remove -f ${CMAKE_BINARY_DIR}/www
    COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_SOURCE_DIR}/www ${CMAKE_BINARY_DIR}/www
    COMMENT "Creating www symlink to ${CMAKE_SOURCE_DIR}/www"
)
