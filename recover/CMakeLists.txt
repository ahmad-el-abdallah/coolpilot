cmake_minimum_required(VERSION 3.21)
project(coolpilot-recover VERSION 0.1.0 LANGUAGES C CXX)

# The helper behind the "Recover" side of the Wipe & recover page. It reads drives and never writes to them.
# Apart from the wipe helper on purpose: the program that destroys data never holds an old drive open.
# install.sh builds it when The Sleuth Kit's library, libfuse 3 and zlib are present; the page works without it.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core DBus)
find_package(Qt6 COMPONENTS Test)
find_package(ZLIB REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FUSE3 REQUIRED IMPORTED_TARGET fuse3)
find_path(TSK_INCLUDE tsk/libtsk.h REQUIRED)
find_library(TSK_LIBRARY tsk REQUIRED)

file(GLOB recover_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM recover_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
set(CMAKE_AUTOMOC ON)
add_library(recover_core STATIC ${recover_sources} ../common/inhibitor.cpp ../common/inhibitor.h)
target_include_directories(recover_core PUBLIC src ../common)
target_include_directories(recover_core SYSTEM PUBLIC ${TSK_INCLUDE})
target_link_libraries(recover_core PUBLIC Qt6::Core Qt6::DBus ZLIB::ZLIB PkgConfig::FUSE3 ${TSK_LIBRARY})
target_compile_options(recover_core PUBLIC -Wall -Wextra)

add_executable(coolpilot-recover src/main.cpp)
target_link_libraries(coolpilot-recover PRIVATE recover_core)
target_compile_definitions(coolpilot-recover PRIVATE APP_VERSION="${PROJECT_VERSION}")

if(Qt6Test_FOUND)
  enable_testing()
  add_executable(recover_tests tests/recover_tests.cpp)
  target_link_libraries(recover_tests PRIVATE recover_core Qt6::Test)
  target_compile_definitions(recover_tests PRIVATE APP_BINARY="$<TARGET_FILE:coolpilot-recover>")
  add_dependencies(recover_tests coolpilot-recover)
  add_test(NAME recover_tests COMMAND recover_tests)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilot-recover RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
