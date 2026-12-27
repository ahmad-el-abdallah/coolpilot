cmake_minimum_required(VERSION 3.21)
project(coolpilotd VERSION 0.1.0 LANGUAGES CXX)

# The CoolPilot service (rewrite phase 2): runs as root, no interface, Qt Core and Network only.
# install.sh builds and installs it as /opt/coolpilot/libexec/coolpilotd.
# Tested with the contract suite: cd tests && COOLPILOT_CONTRACT_CMD=<this binary> pytest

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# 6.4 is what Debian 12 and Ubuntu 24.04 ship.
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Network)
find_package(Qt6 6.4 OPTIONAL_COMPONENTS Test)
find_package(SQLite3 REQUIRED)  # the black box history (sqlite3.h and libsqlite3; Debian: libsqlite3-dev)

file(GLOB_RECURSE service_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_executable(coolpilotd ${service_sources})
target_link_libraries(coolpilotd PRIVATE Qt6::Core Qt6::Network ${SQLite3_LIBRARIES})
target_include_directories(coolpilotd PRIVATE src ${SQLite3_INCLUDE_DIRS})
target_compile_options(coolpilotd PRIVATE -Wall -Wextra)
target_compile_definitions(coolpilotd PRIVATE SERVICE_VERSION="${PROJECT_VERSION}" QT_NO_CAST_FROM_BYTEARRAY)
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  target_link_options(coolpilotd PRIVATE -s)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilotd RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)

# The alert rules (src/records/watcher.cpp) have their own tests: ctest runs them.
if(TARGET Qt6::Test)
  enable_testing()
  add_executable(watcher_test tests/watcher_test.cpp src/records/watcher.cpp)
  target_include_directories(watcher_test PRIVATE src)
  target_link_libraries(watcher_test PRIVATE Qt6::Core Qt6::Test)
  add_test(NAME watcher COMMAND watcher_test)
  # The display arithmetic must equal Python's on every case of tests/golden/layout.json (frozen when the Python version was removed)
  add_executable(layout_test tests/layout_test.cpp src/displays/displaylayout.cpp)
  target_include_directories(layout_test PRIVATE src)
  target_link_libraries(layout_test PRIVATE Qt6::Core Qt6::Test)
  target_compile_definitions(layout_test PRIVATE LAYOUT_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/layout.json")
  add_test(NAME layout COMMAND layout_test)
  # Reading GVariant text (GNOME) must equal Python's on every case of tests/golden/gvariant.json (frozen when the Python version was removed)
  add_executable(gvariant_test tests/gvariant_test.cpp src/displays/gvariant.cpp)
  target_include_directories(gvariant_test PRIVATE src)
  target_link_libraries(gvariant_test PRIVATE Qt6::Core Qt6::Test)
  target_compile_definitions(gvariant_test PRIVATE GVARIANT_GOLDEN="${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/gvariant.json")
  add_test(NAME gvariant COMMAND gvariant_test)
endif()
