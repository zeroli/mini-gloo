cmake_minimum_required(VERSION 3.10)
project(mini_gloo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 所有头文件在当前目录
include_directories(${CMAKE_CURRENT_SOURCE_DIR})

# 主示例程序
add_executable(mini_gloo_example example.cpp)

# 在 Windows 上需要链接 ws2_32（网络库）
if(WIN32)
    target_link_libraries(mini_gloo_example ws2_32)
endif()

# 需要线程支持（多线程模拟多进程）
find_package(Threads REQUIRED)
target_link_libraries(mini_gloo_example Threads::Threads)
