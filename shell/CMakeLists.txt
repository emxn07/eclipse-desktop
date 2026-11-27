cmake_minimum_required(VERSION 3.20)
project(eclipse VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2")
set(CMAKE_C_FLAGS_RELEASE "-O2")
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
add_compile_definitions(ECLIPSE_VERSION="${PROJECT_VERSION}")
# Only load the libraries a program really uses: each one costs start-up time and memory.
add_link_options(-Wl,--as-needed)

find_package(PkgConfig REQUIRED)
# What everything links: Wayland, drawing, text, keyboard, D-Bus, PipeWire, and the two
# image decoders (PNG comes with cairo; SVG is loaded on demand, see core/image.cpp).
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET
  wayland-client cairo pangocairo xkbcommon libsystemd libpipewire-0.3 libjpeg libwebp)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
pkg_get_variable(WAYLAND_SCANNER wayland-scanner wayland_scanner)
# nlohmann-json is header-only; use the system package if it's there, else the copy in third_party/.
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
  add_library(nlohmann_json INTERFACE)
  target_include_directories(nlohmann_json INTERFACE ${CMAKE_SOURCE_DIR}/third_party)
  add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
endif()

# Generate C bindings for the Wayland protocols the shell speaks.
set(GEN ${CMAKE_BINARY_DIR}/protocols)
file(MAKE_DIRECTORY ${GEN})
function(wl_protocol xml name)
  add_custom_command(
    OUTPUT ${GEN}/${name}.h ${GEN}/${name}.c
    COMMAND ${WAYLAND_SCANNER} client-header ${xml} ${GEN}/${name}.h
    COMMAND ${WAYLAND_SCANNER} private-code ${xml} ${GEN}/${name}.c
    DEPENDS ${xml})
  list(APPEND PROTO_SRC ${GEN}/${name}.c)
  set(PROTO_SRC ${PROTO_SRC} PARENT_SCOPE)
endfunction()
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml xdg-shell-client-protocol)
wl_protocol(${CMAKE_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml wlr-layer-shell-unstable-v1-client-protocol)
# cursor-shape lets us ask for the normal arrow without loading a cursor theme ourselves
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/stable/tablet/tablet-v2.xml tablet-v2-client-protocol)
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/staging/cursor-shape/cursor-shape-v1.xml cursor-shape-v1-client-protocol)
# a surface of one flat colour without a pixel buffer (the launcher's full-screen backdrop)
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml viewporter-client-protocol)
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/staging/single-pixel-buffer/single-pixel-buffer-v1.xml single-pixel-buffer-v1-client-protocol)
# "nobody has touched anything for N minutes", from the compositor instead of a timer of our own
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/staging/ext-idle-notify/ext-idle-notify-v1.xml ext-idle-notify-v1-client-protocol)
# the lock screen: the compositor itself keeps the session locked until we unlock it
wl_protocol(${WAYLAND_PROTOCOLS_DIR}/staging/ext-session-lock/ext-session-lock-v1.xml ext-session-lock-v1-client-protocol)

add_library(eclipse_core STATIC
  src/core/client.cpp
  src/core/surface.cpp
  src/core/draw.cpp
  src/core/util.cpp
  src/core/config.cpp
  src/core/theme.cpp
  src/core/status.cpp
  src/core/apps.cpp
  src/core/calc.cpp
  src/core/audio.cpp
  src/core/dbus.cpp
  src/core/wifi.cpp
  src/core/weather.cpp
  src/core/calendar.cpp
  src/core/backlight.cpp
  src/core/image.cpp
  src/core/icontheme.cpp
  src/core/ipc.cpp
  ${PROTO_SRC})
target_include_directories(eclipse_core PUBLIC src/core ${GEN})
target_link_libraries(eclipse_core PUBLIC PkgConfig::DEPS ${CMAKE_DL_LIBS} PRIVATE nlohmann_json::nlohmann_json)

# eclipsed: the part that is always running
add_executable(eclipsed
  src/eclipsed/main.cpp
  src/eclipsed/bar.cpp
  src/eclipsed/hypr.cpp
  src/eclipsed/sysinfo.cpp
  src/eclipsed/notify.cpp
  src/eclipsed/wallpaper.cpp
  src/eclipsed/timer.cpp
  src/eclipsed/dock.cpp
  src/eclipsed/deskclock.cpp
  src/eclipsed/deskwidgets.cpp
  src/eclipsed/session.cpp
  src/eclipsed/tray.cpp
  src/eclipsed/taskbar.cpp
  src/eclipsed/tooltip.cpp
  src/eclipsed/privacy.cpp
  src/eclipsed/forecast.cpp
  src/eclipsed/agenda.cpp
  src/eclipsed/custom.cpp
  src/eclipsed/visualizer.cpp
  src/eclipsed/osd.cpp)
target_link_libraries(eclipsed PRIVATE eclipse_core nlohmann_json::nlohmann_json)

# eclipse-launch: the launcher and every panel; runs only while one is open
add_executable(eclipse-launch
  src/launch/main.cpp
  src/launch/modes.cpp)
target_link_libraries(eclipse-launch PRIVATE eclipse_core nlohmann_json::nlohmann_json)

# eclipse-lock: the lock screen; runs only while the session is locked
pkg_check_modules(PAM REQUIRED IMPORTED_TARGET pam)
add_executable(eclipse-lock
  src/lock/main.cpp
  src/lock/auth.cpp)
target_link_libraries(eclipse-lock PRIVATE eclipse_core PkgConfig::PAM)

# eclipse-msg: what keybinds run to talk to eclipsed. Plain C and libc only, so it starts instantly.
add_executable(eclipse-msg src/msg/main.c)

install(TARGETS eclipsed eclipse-launch eclipse-lock eclipse-msg RUNTIME DESTINATION bin)

# Tests need nothing but a C++ compiler: cmake -DECLIPSE_TESTS=ON, then ctest.
option(ECLIPSE_TESTS "Build the test programs" OFF)
if(ECLIPSE_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
