cmake_minimum_required(VERSION 3.21)
project(coolpilot-cli VERSION 0.1.0 LANGUAGES CXX)

# The `coolpilot` command (rewrite phase 2, step 2f/5): status, mode, fans, profile, charge, display, alerts, export, import, open, bar.
# It talks to the C++ service (coolpilotd) over its Unix socket, so it works only with that one and is NOT installed by install.sh yet
# (the Python `coolpilot` command stays until phase 3). Qt Core only. Tested by backend/contract/test_cli.py against the Python command.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core)

# the words of `status` and `bar` are shared with coolpilot-bar
add_executable(coolpilot-cli src/main.cpp ../bar/src/statustext.cpp)
target_include_directories(coolpilot-cli PRIVATE ../bar/src)
target_link_libraries(coolpilot-cli PRIVATE Qt6::Core)
target_compile_options(coolpilot-cli PRIVATE -Wall -Wextra)
target_compile_definitions(coolpilot-cli PRIVATE QT_NO_CAST_FROM_BYTEARRAY)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  target_link_options(coolpilot-cli PRIVATE -s)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilot-cli RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
