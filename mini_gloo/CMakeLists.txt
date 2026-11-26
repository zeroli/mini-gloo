# mini_gloo 核心库。每一步新增的源文件都追加到这个列表中。
set(MINI_GLOO_SRCS
  allgather.cc
  allreduce.cc
  alltoall.cc
  barrier.cc
  broadcast.cc
  context.cc
  gather.cc
  reduce.cc
  scatter.cc
  types.cc
  common/logging.cc
  rendezvous/context.cc
  rendezvous/file_store.cc
  rendezvous/hash_store.cc
  rendezvous/prefix_store.cc
  transport/context.cc
  transport/tcp/address.cc
  transport/tcp/context.cc
  transport/tcp/device.cc
  transport/tcp/listener.cc
  transport/tcp/matcher.cc
  transport/tcp/net.cc
  transport/tcp/pair.cc
  transport/tcp/socket.cc
  transport/tcp/unbound_buffer.cc
)

add_library(mini_gloo STATIC ${MINI_GLOO_SRCS})

# 头文件使用 "mini_gloo/xxx.h" 的形式包含，与 gloo 的 "gloo/xxx.h" 对应。
target_include_directories(mini_gloo PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(mini_gloo PUBLIC Threads::Threads)

if(WIN32)
  target_compile_definitions(mini_gloo PUBLIC
    _WIN32_WINNT=0x0A00 WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(mini_gloo PUBLIC ws2_32)
endif()

if(MSVC)
  target_compile_options(mini_gloo PRIVATE /W4)
else()
  target_compile_options(mini_gloo PRIVATE -Wall -Wextra)
endif()
