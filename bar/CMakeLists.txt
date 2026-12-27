cmake_minimum_required(VERSION 3.21)
project(coolpilot-bar VERSION 0.1.0 LANGUAGES CXX)

# `coolpilot bar` for status bars (Omarchy's bar, Waybar), run every few seconds. Qt Core only and no
# event loop, so one run costs a few milliseconds instead of starting Python. install.sh builds it
# when CMake and Qt 6 are present; without it the `coolpilot` command falls back to the Python one.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core)

add_executable(coolpilot-bar src/main.cpp ../common/statustext.cpp)
target_include_directories(coolpilot-bar PRIVATE ../common)
target_link_libraries(coolpilot-bar PRIVATE Qt6::Core)
target_compile_options(coolpilot-bar PRIVATE -Wall -Wextra)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  target_link_options(coolpilot-bar PRIVATE -s)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilot-bar RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
