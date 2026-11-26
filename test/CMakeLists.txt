# 每个模块一个测试可执行文件，并注册到 ctest。
add_library(mini_test_main STATIC test_main.cc)
target_include_directories(mini_test_main PUBLIC ${PROJECT_SOURCE_DIR})
target_link_libraries(mini_test_main PUBLIC mini_gloo)

function(mini_gloo_add_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE mini_test_main)
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES TIMEOUT 120)
endfunction()

mini_gloo_add_test(test_version version_test.cc)
mini_gloo_add_test(test_common common_test.cc)
mini_gloo_add_test(test_store store_test.cc)
mini_gloo_add_test(test_socket socket_test.cc)
mini_gloo_add_test(test_transport_connect transport_connect_test.cc)
mini_gloo_add_test(test_transport_data transport_data_test.cc)
mini_gloo_add_test(test_context context_test.cc)
