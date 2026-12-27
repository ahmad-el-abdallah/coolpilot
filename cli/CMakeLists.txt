cmake_minimum_required(VERSION 3.21)
project(coolpilot-cli VERSION 0.1.0 LANGUAGES CXX)

# The `coolpilot` command : status, mode, fans, profile, charge, display, alerts, export, import, open, bar.
# It talks to the service (coolpilotd) over its Unix socket. Qt Core only. Tested by tests/contract/test_cli_command.py.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core)

# the words of `status` and `bar` are shared with coolpilot-bar
add_executable(coolpilot-cli src/main.cpp ../common/statustext.cpp)
target_include_directories(coolpilot-cli PRIVATE ../common)
target_link_libraries(coolpilot-cli PRIVATE Qt6::Core)
target_compile_options(coolpilot-cli PRIVATE -Wall -Wextra)
target_compile_definitions(coolpilot-cli PRIVATE QT_NO_CAST_FROM_BYTEARRAY)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  target_link_options(coolpilot-cli PRIVATE -s)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilot-cli RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
