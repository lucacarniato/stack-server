cmake_minimum_required(VERSION 3.19.3)

project(StackServer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# For example -DSTACK_SERVER_SANITIZERS=address,undefined or -DSTACK_SERVER_SANITIZERS=thread
set(STACK_SERVER_SANITIZERS "" CACHE STRING "Sanitizers to enable (GCC and Clang)")

find_package(Boost 1.70 REQUIRED)
find_package(Threads REQUIRED)

add_library(stack_server_lib STATIC src/TCPConnection.cpp src/TCPServer.cpp)
target_include_directories(stack_server_lib PUBLIC include)
target_link_libraries(stack_server_lib PUBLIC Boost::headers Threads::Threads)
if(NOT MSVC)
  target_compile_options(stack_server_lib PUBLIC -Wall -Wextra -Wpedantic)
endif()
if(STACK_SERVER_SANITIZERS)
  target_compile_options(stack_server_lib PUBLIC -fsanitize=${STACK_SERVER_SANITIZERS} -fno-omit-frame-pointer)
  target_link_options(stack_server_lib PUBLIC -fsanitize=${STACK_SERVER_SANITIZERS})
endif()

add_executable(stack_server src/main.cpp)
target_link_libraries(stack_server PRIVATE stack_server_lib)

include(CTest)
if(BUILD_TESTING)
  add_executable(stack_server_tests tests/TCPServerTests.cpp)
  target_link_libraries(stack_server_tests PRIVATE stack_server_lib)
  add_test(NAME stack_server_tests COMMAND stack_server_tests)
  set_tests_properties(stack_server_tests PROPERTIES TIMEOUT 60)
endif()
