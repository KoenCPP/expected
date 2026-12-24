cmake_minimum_required(VERSION 3.20)
project(expected LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(expected main.cpp expected.hpp)

if(MSVC)
    target_compile_options(expected PRIVATE /W4 /permissive-)
else()
    target_compile_options(expected PRIVATE -Wall -Wextra)
endif()
