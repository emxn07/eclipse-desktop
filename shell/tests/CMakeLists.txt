# Test programs. None of these are installed.
#
#   lock-test.sh drives them: it starts a throwaway Hyprland, locks IT (never your own
#   session) with the test builds below, types into it and checks what happened.

wl_protocol(${CMAKE_CURRENT_SOURCE_DIR}/virtual-keyboard-unstable-v1.xml virtual-keyboard-unstable-v1-client-protocol)
add_executable(typekeys typekeys.c ${GEN}/virtual-keyboard-unstable-v1-client-protocol.c)
target_include_directories(typekeys PRIVATE ${GEN})
target_link_libraries(typekeys PRIVATE PkgConfig::DEPS)

add_executable(minimize-client minimize-client.c ${GEN}/xdg-shell-client-protocol.c)
target_include_directories(minimize-client PRIVATE ${GEN})
target_link_libraries(minimize-client PRIVATE PkgConfig::DEPS)

# The real lock screen, built twice against PAM folders of our own: one that accepts any
# password and one that accepts none. Everything else is the code that ships.
set(PAM_DIRS ${CMAKE_CURRENT_BINARY_DIR}/pam)
file(WRITE ${PAM_DIRS}/accept/eclipse-lock-test "auth required pam_permit.so\n")
file(WRITE ${PAM_DIRS}/reject/eclipse-lock-test "auth required pam_deny.so\n")
foreach(kind accept reject)
  add_executable(eclipse-lock-${kind} ../src/lock/main.cpp ../src/lock/auth.cpp)
  target_compile_definitions(eclipse-lock-${kind} PRIVATE ECLIPSE_LOCK_TEST_PAM_DIR="${PAM_DIRS}/${kind}")
  target_link_libraries(eclipse-lock-${kind} PRIVATE eclipse_core PkgConfig::PAM)
endforeach()

add_executable(calc-test calc-test.cpp ../src/core/calc.cpp)
target_include_directories(calc-test PRIVATE ../src/core)
add_test(NAME calculator COMMAND calc-test)
add_executable(calendar-test calendar-test.cpp)
target_link_libraries(calendar-test PRIVATE eclipse_core)
add_test(NAME calendar COMMAND calendar-test)
add_executable(open-test open-test.cpp)
target_link_libraries(open-test PRIVATE eclipse_core)
add_test(NAME open-by-type COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/open-test.sh ${CMAKE_BINARY_DIR})
add_test(NAME lock-screen COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/lock-test.sh ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME idle-and-sleep COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/idle-test.sh ${CMAKE_BINARY_DIR})
add_test(NAME tray-menus COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tray-test.sh ${CMAKE_BINARY_DIR})
add_test(NAME theme-desktop COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/theme-test.sh ${CMAKE_BINARY_DIR})
