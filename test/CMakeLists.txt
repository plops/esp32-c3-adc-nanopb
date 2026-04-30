cmake_minimum_required(VERSION 3.16)
project(daq_tests CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(${CMAKE_SOURCE_DIR}/../include)

add_executable(test_stream_stats test_stream_stats.cpp)
add_executable(test_framing test_framing.cpp)

enable_testing()
add_test(NAME stream_stats COMMAND test_stream_stats)
add_test(NAME framing COMMAND test_framing)
