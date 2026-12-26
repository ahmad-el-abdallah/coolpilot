cmake_minimum_required(VERSION 3.21)
project(coolpilot-window VERSION 0.1.0 LANGUAGES CXX)

# The CoolPilot window: Qt Quick, drawn by the CPU or the integrated GPU, no browser engine.
# It talks to the running CoolPilot service (src/client.*), so it can be tried next to the web page.
# Built and used from this folder until the web page goes away (docs/native-rewrite-plan.md).

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# 6.4 is what Debian 12 and Ubuntu 24.04 ship.
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Svg Network DBus)

# What the service used to do for the user's own programs (Vibe, Omo Agent, Wipe files): built once, used by the window and by coolpilot-tools
file(GLOB tools_sources CONFIGURE_DEPENDS src/tools/*.cpp src/tools/*.h)
add_library(usertools STATIC ${tools_sources})
target_include_directories(usertools PUBLIC src/tools)
target_link_libraries(usertools PUBLIC Qt6::Core Qt6::Network)
target_compile_options(usertools PRIVATE -Wall -Wextra)
target_compile_definitions(usertools PRIVATE QT_NO_CAST_FROM_BYTEARRAY)

# Not installed: the contract tests ask the same routes of the Python service and of this one (see tools/main.cpp)
add_executable(coolpilot-tools tools/main.cpp)
target_link_libraries(coolpilot-tools PRIVATE usertools Qt6::Network)
target_compile_options(coolpilot-tools PRIVATE -Wall -Wextra)

file(GLOB window_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
add_executable(coolpilot-window ${window_sources})
target_link_libraries(coolpilot-window PRIVATE usertools)
target_link_libraries(coolpilot-window PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg Qt6::Network Qt6::DBus)
target_compile_options(coolpilot-window PRIVATE -Wall -Wextra)
target_compile_definitions(coolpilot-window PRIVATE WINDOW_VERSION="${PROJECT_VERSION}" QT_NO_CAST_FROM_BYTEARRAY)

# The QML goes in as source, never as compiled caches: those only match the one Qt version they
# were built with, and the same binary should run on several.
file(GLOB window_qml CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} src/qml/*.qml src/qml/*.js)
file(GLOB window_assets CONFIGURE_DEPENDS RELATIVE ${CMAKE_SOURCE_DIR} src/icons/*.svg src/fonts/*.ttf src/coolpilot.svg src/vibe.svg)
foreach(file ${window_qml})
  get_filename_component(name ${file} NAME)
  set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS qml/${name})
endforeach()
foreach(file ${window_assets})
  string(REGEX REPLACE "^src/" "" name ${file})
  set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()
qt_add_resources(coolpilot-window "window_files" PREFIX "/" FILES ${window_qml} ${window_assets})
if(CMAKE_BUILD_TYPE STREQUAL "Release")
  target_link_options(coolpilot-window PRIVATE -s)
endif()

include(GNUInstallDirs)
install(TARGETS coolpilot-window RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/coolpilot)
