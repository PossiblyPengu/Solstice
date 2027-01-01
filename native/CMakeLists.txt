cmake_minimum_required(VERSION 3.21)

project(Solstice LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SOLSTICE_VERSION)
string(STRIP "${SOLSTICE_VERSION}" SOLSTICE_VERSION)
configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h" @ONLY)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

qt_add_executable(solstice
  src/main.cpp
  src/battery.cpp src/battery.h
  src/config.cpp src/config.h
  src/controller.cpp src/controller.h
  src/covers.cpp src/covers.h
  src/engine.cpp src/engine.h
  src/gamestream.cpp src/gamestream.h
  src/host.cpp src/host.h
  src/mainwindow.cpp src/mainwindow.h
  src/moonconfig.cpp src/moonconfig.h
  src/overlay.cpp src/overlay.h
  src/hotkeys.cpp src/hotkeys.h
  src/steam.cpp src/steam.h
  src/streamlog.cpp src/streamlog.h
  src/streamwatch.cpp src/streamwatch.h
  src/theme.cpp src/theme.h
  resources.qrc
)

target_include_directories(solstice PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(solstice PRIVATE SOLSTICE_VERSION="${SOLSTICE_VERSION}")
target_link_libraries(solstice PRIVATE Qt6::Widgets Qt6::Network)

if(UNIX AND NOT APPLE)
  find_package(X11 REQUIRED)
  find_package(PkgConfig REQUIRED)
  find_package(OpenSSL REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  target_link_libraries(solstice PRIVATE X11::X11 PkgConfig::SDL2 OpenSSL::Crypto)
endif()

if(WIN32)
  file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/solstice.ico" SOLSTICE_ICON_PATH)
  string(REPLACE "\\" "\\\\" SOLSTICE_ICON_PATH "${SOLSTICE_ICON_PATH}")
  configure_file(resources/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
  target_sources(solstice PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
  set_target_properties(solstice PROPERTIES WIN32_EXECUTABLE TRUE)
  target_compile_options(solstice PRIVATE /utf-8)
endif()

install(TARGETS solstice RUNTIME DESTINATION bin)

enable_testing()
add_test(NAME self-test COMMAND solstice --self-test)
