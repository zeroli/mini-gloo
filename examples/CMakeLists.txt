add_executable(mini_gloo_demo demo.cc)
target_link_libraries(mini_gloo_demo PRIVATE mini_gloo)

if(MINI_GLOO_BUILD_TESTS)
  # 多进程冒烟测试：同时启动 4 个 mini_gloo_demo 进程，验证它们都成功退出。
  add_test(NAME multiprocess_demo
    COMMAND ${CMAKE_COMMAND}
      -DDEMO=$<TARGET_FILE:mini_gloo_demo>
      -DSIZE=4
      -DSTORE_DIR=${CMAKE_CURRENT_BINARY_DIR}/rdzv
      -P ${CMAKE_CURRENT_SOURCE_DIR}/run_multiprocess.cmake)
  set_tests_properties(multiprocess_demo PROPERTIES TIMEOUT 120)
endif()
