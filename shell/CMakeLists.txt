cmake_minimum_required(VERSION 3.20)
project(eclipse VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2")
add_compile_options(-Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DEPS REQUIRED IMPORTED_TARGET
  wayland-client cairo pangocairo xkbcommon libsystemd gdk-pixbuf-2.0)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
pkg_get_variable(WAYLAND_SCANNER wayland-scanner wayland_scanner)
# nlohmann-json is header-only; use the system package if it's there, else the copy in third_party/.
find_package(nlohmann_json QUIET)
if(NOT nlohmann_json_FOUND)
  add_library(nlohmann_json INTERFACE)
  target_include_directories(nlohmann_json INTERFACE ${CMAKE_SOURCE_DIR}/third_party)
  add_library(nlohmann_json::nlohmann_json ALIAS nlohmann_json)
endif()

# Generate C bindings for the two Wayland protocols the shell speaks.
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

add_library(eclipse_core STATIC
  src/core/client.cpp
  src/core/surface.cpp
  src/core/draw.cpp
  src/core/util.cpp
  src/core/config.cpp
  src/core/status.cpp
  src/core/apps.cpp
  ${PROTO_SRC})
target_include_directories(eclipse_core PUBLIC src/core ${GEN})
target_link_libraries(eclipse_core PUBLIC PkgConfig::DEPS)

add_executable(eclipsed
  src/eclipsed/main.cpp
  src/eclipsed/bar.cpp
  src/eclipsed/hypr.cpp
  src/eclipsed/sysinfo.cpp
  src/eclipsed/notify.cpp
  src/eclipsed/wallpaper.cpp
  src/eclipsed/osd.cpp
  src/eclipsed/dock.cpp)
target_link_libraries(eclipsed PRIVATE eclipse_core nlohmann_json::nlohmann_json)

add_executable(eclipse-launch
  src/launch/main.cpp
  src/launch/modes.cpp)
target_link_libraries(eclipse-launch PRIVATE eclipse_core nlohmann_json::nlohmann_json)

install(TARGETS eclipsed eclipse-launch RUNTIME DESTINATION bin)
