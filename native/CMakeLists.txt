cmake_minimum_required(VERSION 3.21)

project(Solstice LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SOLSTICE_VERSION)
string(STRIP "${SOLSTICE_VERSION}" SOLSTICE_VERSION)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/engine-src/moonlight/app/version.txt" MOONLIGHT_VERSION)
string(STRIP "${MOONLIGHT_VERSION}" MOONLIGHT_VERSION)
configure_file(src/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/version.h" @ONLY)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Gui)

set(MOONLIGHT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/engine-src/moonlight")
set(MOONLIGHT_APP_DIR "${MOONLIGHT_DIR}/app")
set(MOONLIGHT_COMMON_DIR "${MOONLIGHT_DIR}/moonlight-common-c/moonlight-common-c")
set(MOONLIGHT_QMDNS_DIR "${MOONLIGHT_DIR}/qmdnsengine/qmdnsengine")
set(MOONLIGHT_H264_DIR "${MOONLIGHT_DIR}/h264bitstream")

if(UNIX AND NOT APPLE)
  find_package(X11 REQUIRED)
  find_package(PkgConfig REQUIRED)
  find_package(OpenSSL REQUIRED)
  pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
  pkg_check_modules(SDL2TTF REQUIRED IMPORTED_TARGET SDL2_ttf)
  pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswscale)
  pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus)
  pkg_check_modules(PLACEBO REQUIRED IMPORTED_TARGET libplacebo)
  pkg_check_modules(VULKAN REQUIRED IMPORTED_TARGET vulkan)
  pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl glesv2)
  pkg_check_modules(LIBVA REQUIRED IMPORTED_TARGET libva)
  pkg_check_modules(LIBVA_X11 REQUIRED IMPORTED_TARGET libva-x11)
  pkg_check_modules(VDPAU IMPORTED_TARGET vdpau)
endif()

if(WIN32)
  set(MOONLIGHT_WIN_INCLUDE "${MOONLIGHT_DIR}/libs/windows/include")
  set(MOONLIGHT_WIN_LIB "${MOONLIGHT_DIR}/libs/windows/lib/x64")
  if(NOT EXISTS "${MOONLIGHT_WIN_LIB}/libplacebo.lib")
    message(FATAL_ERROR "Moonlight's Windows dependencies are missing. Run engine-src/moonlight/setup-deps.ps1 first.")
  endif()
endif()

# ---- Moonlight's streaming core, compiled from the fork in engine-src ---------

add_library(h264bitstream STATIC
  "${MOONLIGHT_H264_DIR}/h264_nal.c"
  "${MOONLIGHT_H264_DIR}/h264_stream.c"
  "${MOONLIGHT_H264_DIR}/h264_stream.h"
  "${MOONLIGHT_H264_DIR}/bs.h"
)
target_include_directories(h264bitstream PUBLIC "${MOONLIGHT_H264_DIR}")
set_target_properties(h264bitstream PROPERTIES C_STANDARD 99)

add_library(qmdnsengine STATIC
  "${MOONLIGHT_QMDNS_DIR}/src/src/abstractserver.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/bitmap.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/browser.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/cache.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/dns.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/hostname.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/mdns.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/message.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/prober.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/provider.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/query.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/record.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/resolver.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/server.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/service.cpp"
  "${MOONLIGHT_QMDNS_DIR}/src/src/bitmap_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/browser_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/cache_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/hostname_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/message_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/prober_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/provider_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/query_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/record_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/resolver_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/server_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/src/service_p.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/abstractserver.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/bitmap.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/browser.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/cache.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/dns.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/hostname.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/mdns.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/message.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/prober.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/provider.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/query.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/record.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/resolver.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/server.h"
  "${MOONLIGHT_QMDNS_DIR}/src/include/qmdnsengine/service.h"
)
target_include_directories(qmdnsengine PUBLIC "${MOONLIGHT_QMDNS_DIR}/src/include" "${MOONLIGHT_DIR}/qmdnsengine")
target_compile_definitions(qmdnsengine PRIVATE QT_NO_SIGNALS_SLOTS_KEYWORDS QT_NO_FOREACH)
target_link_libraries(qmdnsengine PUBLIC Qt6::Network)

add_library(moonlight-common-c STATIC
  "${MOONLIGHT_COMMON_DIR}/enet/callbacks.c"
  "${MOONLIGHT_COMMON_DIR}/enet/compress.c"
  "${MOONLIGHT_COMMON_DIR}/enet/host.c"
  "${MOONLIGHT_COMMON_DIR}/enet/list.c"
  "${MOONLIGHT_COMMON_DIR}/enet/packet.c"
  "${MOONLIGHT_COMMON_DIR}/enet/peer.c"
  "${MOONLIGHT_COMMON_DIR}/enet/protocol.c"
  "${MOONLIGHT_COMMON_DIR}/enet/unix.c"
  "${MOONLIGHT_COMMON_DIR}/enet/win32.c"
  "${MOONLIGHT_COMMON_DIR}/nanors/deps/obl/oblas_common.c"
  "${MOONLIGHT_COMMON_DIR}/nanors/deps/obl/oblas_lite.c"
  "${MOONLIGHT_COMMON_DIR}/nanors/rs.c"
  "${MOONLIGHT_COMMON_DIR}/src/AudioStream.c"
  "${MOONLIGHT_COMMON_DIR}/src/ByteBuffer.c"
  "${MOONLIGHT_COMMON_DIR}/src/Connection.c"
  "${MOONLIGHT_COMMON_DIR}/src/ConnectionTester.c"
  "${MOONLIGHT_COMMON_DIR}/src/ControlStream.c"
  "${MOONLIGHT_COMMON_DIR}/src/FakeCallbacks.c"
  "${MOONLIGHT_COMMON_DIR}/src/InputStream.c"
  "${MOONLIGHT_COMMON_DIR}/src/LinkedBlockingQueue.c"
  "${MOONLIGHT_COMMON_DIR}/src/Misc.c"
  "${MOONLIGHT_COMMON_DIR}/src/Platform.c"
  "${MOONLIGHT_COMMON_DIR}/src/PlatformCrypto.c"
  "${MOONLIGHT_COMMON_DIR}/src/PlatformSockets.c"
  "${MOONLIGHT_COMMON_DIR}/src/RecorderCallbacks.c"
  "${MOONLIGHT_COMMON_DIR}/src/RtpAudioQueue.c"
  "${MOONLIGHT_COMMON_DIR}/src/RtpVideoQueue.c"
  "${MOONLIGHT_COMMON_DIR}/src/RtspConnection.c"
  "${MOONLIGHT_COMMON_DIR}/src/RtspParser.c"
  "${MOONLIGHT_COMMON_DIR}/src/SdpGenerator.c"
  "${MOONLIGHT_COMMON_DIR}/src/SimpleStun.c"
  "${MOONLIGHT_COMMON_DIR}/src/VideoDepacketizer.c"
  "${MOONLIGHT_COMMON_DIR}/src/VideoStream.c"
)
target_include_directories(moonlight-common-c PUBLIC "${MOONLIGHT_COMMON_DIR}/src")
target_include_directories(moonlight-common-c PRIVATE
  "${MOONLIGHT_COMMON_DIR}/enet/include"
  "${MOONLIGHT_COMMON_DIR}/nanors"
  "${MOONLIGHT_COMMON_DIR}/nanors/deps"
  "${MOONLIGHT_COMMON_DIR}/nanors/deps/obl"
)
target_compile_definitions(moonlight-common-c PRIVATE HAS_SOCKLEN_T)
if(WIN32)
  target_include_directories(moonlight-common-c PRIVATE "${MOONLIGHT_WIN_INCLUDE}" "${MOONLIGHT_WIN_INCLUDE}/x64")
  target_compile_definitions(moonlight-common-c PRIVATE HAS_QOS_FLOWID=1 HAS_PQOS_FLOWID=1)
  target_link_directories(moonlight-common-c PRIVATE "${MOONLIGHT_WIN_LIB}")
  target_link_libraries(moonlight-common-c PRIVATE libcrypto ws2_32 winmm)
else()
  target_compile_definitions(moonlight-common-c PRIVATE
    HAVE_CLOCK_GETTIME=1
    HAS_FCNTL=1
    HAS_IOCTL=1
    HAS_POLL=1
    HAS_GETADDRINFO=1
    HAS_GETNAMEINFO=1
    HAS_GETHOSTBYNAME_R=1
    HAS_GETHOSTBYADDR_R=1
    HAS_INET_PTON=1
    HAS_INET_NTOP=1
    HAS_MSGHDR_FLAGS=1
  )
  target_link_libraries(moonlight-common-c PRIVATE OpenSSL::Crypto)
endif()

set(MOONLIGHT_CORE_SOURCES
  "${MOONLIGHT_APP_DIR}/backend/nvaddress.cpp"
  "${MOONLIGHT_APP_DIR}/backend/nvapp.cpp"
  "${MOONLIGHT_APP_DIR}/backend/computerseeker.cpp"
  "${MOONLIGHT_APP_DIR}/backend/identitymanager.cpp"
  "${MOONLIGHT_APP_DIR}/backend/nvcomputer.cpp"
  "${MOONLIGHT_APP_DIR}/backend/nvhttp.cpp"
  "${MOONLIGHT_APP_DIR}/backend/nvpairingmanager.cpp"
  "${MOONLIGHT_APP_DIR}/backend/computermanager.cpp"
  "${MOONLIGHT_APP_DIR}/backend/boxartmanager.cpp"
  "${MOONLIGHT_APP_DIR}/backend/richpresencemanager.cpp"
  "${MOONLIGHT_APP_DIR}/cli/commandlineparser.cpp"
  "${MOONLIGHT_APP_DIR}/cli/listapps.cpp"
  "${MOONLIGHT_APP_DIR}/cli/pair.cpp"
  "${MOONLIGHT_APP_DIR}/cli/quitstream.cpp"
  "${MOONLIGHT_APP_DIR}/cli/startstream.cpp"
  "${MOONLIGHT_APP_DIR}/settings/compatfetcher.cpp"
  "${MOONLIGHT_APP_DIR}/settings/mappingfetcher.cpp"
  "${MOONLIGHT_APP_DIR}/settings/mappingmanager.cpp"
  "${MOONLIGHT_APP_DIR}/settings/streamingpreferences.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/abstouch.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/gamepad.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/input.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/keyboard.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/mouse.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/input/reltouch.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/session.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/audio/audio.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/audio/renderers/sdlaud.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/bandwidth.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/streamutils.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/overlaymanager.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/genhwaccel.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/sdlvid.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/swframemapper.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/pacer/pacer.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/plvk.cpp"
  "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/plvk_c.c"
  "${MOONLIGHT_APP_DIR}/path.cpp"
  "${MOONLIGHT_APP_DIR}/wm.cpp"
)
set(MOONLIGHT_CORE_HEADERS
  "${MOONLIGHT_APP_DIR}/moonlightsettings.h"
  "${MOONLIGHT_APP_DIR}/SDL_compat.h"
  "${MOONLIGHT_APP_DIR}/backend/nvaddress.h"
  "${MOONLIGHT_APP_DIR}/backend/nvapp.h"
  "${MOONLIGHT_APP_DIR}/backend/computerseeker.h"
  "${MOONLIGHT_APP_DIR}/backend/identitymanager.h"
  "${MOONLIGHT_APP_DIR}/backend/nvcomputer.h"
  "${MOONLIGHT_APP_DIR}/backend/nvhttp.h"
  "${MOONLIGHT_APP_DIR}/backend/nvpairingmanager.h"
  "${MOONLIGHT_APP_DIR}/backend/computermanager.h"
  "${MOONLIGHT_APP_DIR}/backend/boxartmanager.h"
  "${MOONLIGHT_APP_DIR}/backend/richpresencemanager.h"
  "${MOONLIGHT_APP_DIR}/cli/commandlineparser.h"
  "${MOONLIGHT_APP_DIR}/cli/listapps.h"
  "${MOONLIGHT_APP_DIR}/cli/pair.h"
  "${MOONLIGHT_APP_DIR}/cli/quitstream.h"
  "${MOONLIGHT_APP_DIR}/cli/startstream.h"
  "${MOONLIGHT_APP_DIR}/settings/compatfetcher.h"
  "${MOONLIGHT_APP_DIR}/settings/mappingfetcher.h"
  "${MOONLIGHT_APP_DIR}/settings/mappingmanager.h"
  "${MOONLIGHT_APP_DIR}/settings/streamingpreferences.h"
  "${MOONLIGHT_APP_DIR}/streaming/input/input.h"
  "${MOONLIGHT_APP_DIR}/streaming/session.h"
  "${MOONLIGHT_APP_DIR}/streaming/audio/renderers/renderer.h"
  "${MOONLIGHT_APP_DIR}/streaming/audio/renderers/sdl.h"
  "${MOONLIGHT_APP_DIR}/streaming/video/decoder.h"
  "${MOONLIGHT_APP_DIR}/streaming/bandwidth.h"
  "${MOONLIGHT_APP_DIR}/streaming/streamutils.h"
  "${MOONLIGHT_APP_DIR}/streaming/video/overlaymanager.h"
  "${MOONLIGHT_APP_DIR}/path.h"
  "${MOONLIGHT_APP_DIR}/utils.h"
)
add_library(moonlight-core STATIC ${MOONLIGHT_CORE_SOURCES} ${MOONLIGHT_CORE_HEADERS})
set_target_properties(h264bitstream qmdnsengine moonlight-common-c moonlight-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(moonlight-core PUBLIC "${MOONLIGHT_APP_DIR}")
target_compile_definitions(moonlight-core PRIVATE
  HAVE_FFMPEG
  HAVE_LIBPLACEBO_VULKAN
  SDL_MAIN_HANDLED
  VERSION_STR="${MOONLIGHT_VERSION}"
)
target_link_libraries(moonlight-core PUBLIC Qt6::Gui Qt6::Network qmdnsengine moonlight-common-c h264bitstream)

if(WIN32)
  target_sources(moonlight-core PRIVATE
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/dxva2.cpp"
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/d3d11va.cpp"
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/pacer/dxvsyncsource.cpp"
  )
  target_compile_options(moonlight-core PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8> $<$<C_COMPILER_ID:MSVC>:/utf-8>)
  target_include_directories(moonlight-core PUBLIC
    "${MOONLIGHT_WIN_INCLUDE}"
    "${MOONLIGHT_WIN_INCLUDE}/x64"
    "${MOONLIGHT_WIN_INCLUDE}/x64/SDL2"
  )
  target_link_directories(moonlight-core PUBLIC "${MOONLIGHT_WIN_LIB}")
  target_link_libraries(moonlight-core PUBLIC
    libssl libcrypto SDL2 SDL2_ttf avcodec avutil swscale opus libplacebo
    dxgi d3d11 dxva2 d3d9 dwmapi dbghelp ole32 gdi32 user32 ws2_32 winmm
  )
else()
  target_sources(moonlight-core PRIVATE
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/vaapi.cpp"
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/eglvid.cpp"
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/egl_extensions.cpp"
    "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/eglimagefactory.cpp"
  )
  target_compile_definitions(moonlight-core PRIVATE HAVE_LIBVA HAVE_LIBVA_X11 HAVE_EGL HAS_X11)
  target_link_libraries(moonlight-core PUBLIC
    OpenSSL::Crypto
    X11::X11
    PkgConfig::SDL2
    PkgConfig::SDL2TTF
    PkgConfig::FFMPEG
    PkgConfig::OPUS
    PkgConfig::PLACEBO
    PkgConfig::VULKAN
    PkgConfig::EGL
    PkgConfig::LIBVA
    PkgConfig::LIBVA_X11
    ${CMAKE_DL_LIBS}
  )
  if(VDPAU_FOUND)
    target_sources(moonlight-core PRIVATE
      "${MOONLIGHT_APP_DIR}/streaming/video/ffmpeg-renderers/vdpau.cpp"
    )
    target_compile_definitions(moonlight-core PRIVATE HAVE_LIBVDPAU)
    target_link_libraries(moonlight-core PUBLIC PkgConfig::VDPAU)
  endif()
endif()

# ---- Solstice itself ----------------------------------------------------------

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
  src/moonlightengine.cpp src/moonlightengine.h
  src/overlay.cpp src/overlay.h
  src/hotkeys.cpp src/hotkeys.h
  src/steam.cpp src/steam.h
  src/streamlog.cpp src/streamlog.h
  src/streamwatch.cpp src/streamwatch.h
  src/tests.cpp src/tests.h
  src/theme.cpp src/theme.h
  resources.qrc
  moonlight.qrc
)

target_include_directories(solstice PRIVATE src "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(solstice PRIVATE SOLSTICE_VERSION="${SOLSTICE_VERSION}")
target_link_libraries(solstice PRIVATE Qt6::Widgets Qt6::Network moonlight-core)

if(UNIX AND NOT APPLE)
  target_link_libraries(solstice PRIVATE X11::X11 PkgConfig::SDL2 OpenSSL::Crypto)
endif()

if(WIN32)
  file(TO_NATIVE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/solstice.ico" SOLSTICE_ICON_PATH)
  string(REPLACE "\\" "\\\\" SOLSTICE_ICON_PATH "${SOLSTICE_ICON_PATH}")
  configure_file(resources/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
  target_sources(solstice PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
  set_target_properties(solstice PROPERTIES WIN32_EXECUTABLE TRUE)
  target_compile_options(solstice PRIVATE /utf-8)
  file(GLOB MOONLIGHT_WIN_DLLS "${MOONLIGHT_WIN_LIB}/*.dll")
  if(MOONLIGHT_WIN_DLLS)
    add_custom_command(TARGET solstice POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different ${MOONLIGHT_WIN_DLLS} "$<TARGET_FILE_DIR:solstice>")
  endif()
endif()

install(TARGETS solstice RUNTIME DESTINATION bin)

enable_testing()
add_test(NAME self-test COMMAND solstice --self-test)
