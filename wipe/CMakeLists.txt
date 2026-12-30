cmake_minimum_required(VERSION 3.21)
project(coolpilot-wipe VERSION 0.2.0 LANGUAGES CXX)

# The helper behind CoolPilot's "Wipe files" page. Qt Core and D-Bus only: no
# window, no QML. install.sh builds it when CMake and Qt 6 are present, and
# CoolPilot works without it (the page then says it isn't installed).

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core DBus)
find_package(Qt6 COMPONENTS Test)

file(GLOB wipe_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM wipe_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
set(CMAKE_AUTOMOC ON)
add_library(wipe_core STATIC ${wipe_sources} ../common/inhibitor.cpp ../common/inhibitor.h)
target_include_directories(wipe_core PUBLIC src ../common)
target_link_libraries(wipe_core PUBLIC Qt6::Core Qt6::DBus)
target_compile_options(wipe_core PUBLIC -Wall -Wextra)

add_executable(coolpilot-wipe src/main.cpp)
target_link_libraries(coolpilot-wipe PRIVATE wipe_core)
target_compile_definitions(coolpilot-wipe PRIVATE APP_VERSION="${PROJECT_VERSION}")

if(Qt6Test_FOUND)
  enable_testing()
  # The engine by itself, and the check command through the real binary.
  add_executable(engine_tests tests/engine_tests.cpp)
  target_link_libraries(engine_tests PRIVATE wipe_core Qt6::Test)
  target_compile_definitions(engine_tests PRIVATE APP_BINARY="$<TARGET_FILE:coolpilot-wipe>")
  add_dependencies(engine_tests coolpilot-wipe)
  add_test(NAME engine_tests COMMAND engine_tests)

  # The trash view: finding trash folders, and wiping an item together with its record.
  add_executable(trash_tests tests/trash_tests.cpp)
  target_link_libraries(trash_tests PRIVATE wipe_core Qt6::Test)
  target_compile_definitions(trash_tests PRIVATE APP_BINARY="$<TARGET_FILE:coolpilot-wipe>")
  add_dependencies(trash_tests coolpilot-wipe)
  add_test(NAME trash_tests COMMAND trash_tests)

  # Finding deleted files, with stand-ins for The Sleuth Kit's tools, and the wipe tag.
  add_executable(deleted_tests tests/deleted_tests.cpp)
  target_link_libraries(deleted_tests PRIVATE wipe_core Qt6::Test)
  target_compile_definitions(deleted_tests PRIVATE APP_BINARY="$<TARGET_FILE:coolpilot-wipe>")
  add_dependencies(deleted_tests coolpilot-wipe)
  add_test(NAME deleted_tests COMMAND deleted_tests)

  # The free-space wipe, on a tiny drive inside a private namespace.
  add_executable(space_tests tests/space_tests.cpp)
  target_link_libraries(space_tests PRIVATE wipe_core Qt6::Test)
  add_test(NAME space_tests COMMAND space_tests)
endif()

# Scans and wipes the paths it is given without asking. It exists for
# tests/disk-proof, which runs it inside a throwaway virtual machine, and it
# is never installed.
add_executable(wipe_for_proof EXCLUDE_FROM_ALL tests/wipe_for_proof.cpp)
target_link_libraries(wipe_for_proof PRIVATE wipe_core)

include(GNUInstallDirs)
install(TARGETS coolpilot-wipe RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
