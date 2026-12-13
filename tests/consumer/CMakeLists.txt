# Builds a C program against an installed dunnock, through its CMake package (the CI's install check).
cmake_minimum_required(VERSION 3.16)
project(dunnock_consumer C)

find_package(dunnock 2 REQUIRED)
add_executable(consumer main.c)
target_link_libraries(consumer PRIVATE dunnock::dunnock)
