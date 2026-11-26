# 用 CMake 脚本并发启动多个进程。
#
# execute_process 的多个 COMMAND 会作为“管道”同时启动（前一个的 stdout 接到后一个的 stdin），
# 我们不使用 stdin，只是借用它“并发启动多个进程并收集各自退出码”的能力。
#
# 参数：-DDEMO=<可执行文件> -DSIZE=<进程数> -DSTORE_DIR=<rendezvous 目录>

file(REMOVE_RECURSE "${STORE_DIR}")
file(MAKE_DIRECTORY "${STORE_DIR}")

set(commands "")
math(EXPR last "${SIZE} - 1")
foreach(rank RANGE 0 ${last})
  list(APPEND commands COMMAND "${DEMO}" --rank ${rank} --size ${SIZE}
                               --store "${STORE_DIR}" --elements 100000)
endforeach()

execute_process(${commands}
  RESULTS_VARIABLE results
  OUTPUT_VARIABLE output
  ERROR_VARIABLE errors
  TIMEOUT 100)

message("${output}")
message("${errors}")
message("exit codes: ${results}")

foreach(code IN LISTS results)
  if(NOT code EQUAL 0)
    message(FATAL_ERROR "At least one rank failed (exit codes: ${results})")
  endif()
endforeach()

file(REMOVE_RECURSE "${STORE_DIR}")
