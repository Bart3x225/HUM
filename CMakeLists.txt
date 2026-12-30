cmake_minimum_required(VERSION 3.21)
project(hum LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB hum_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM hum_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(hum_core STATIC ${hum_sources})
target_include_directories(hum_core PUBLIC src)
target_link_libraries(hum_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(hum_core PUBLIC -Wall -Wextra)

add_executable(hum src/main.cpp src/resources.qrc)
target_link_libraries(hum PRIVATE hum_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(hum_tests tests/hum_tests.cpp src/resources.qrc)
target_link_libraries(hum_tests PRIVATE hum_core Qt6::Test)
add_test(NAME hum_tests COMMAND hum_tests)
set_tests_properties(hum_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS hum RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/hum.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/hum.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hum)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFT REQUIRED IMPORTED_TARGET fftw3f)
target_link_libraries(hum_core PUBLIC PkgConfig::FFT)
find_package(Qt6 REQUIRED COMPONENTS Concurrent)
target_link_libraries(hum_core PUBLIC Qt6::Concurrent)
find_package(LayerShellQt REQUIRED)
pkg_check_modules(NATIVE REQUIRED IMPORTED_TARGET xcb xcb-shape wayland-client)
target_link_libraries(hum_core PUBLIC LayerShellQt::Interface PkgConfig::NATIVE)

foreach(group audio surface media ui)
  add_executable(${group}_tests tests/${group}_tests.cpp src/resources.qrc)
  target_link_libraries(${group}_tests PRIVATE hum_core Qt6::Test)
  add_test(NAME ${group}_tests COMMAND ${group}_tests)
  set_tests_properties(${group}_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
endforeach()
find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(KF6StatusNotifierItem REQUIRED)
target_link_libraries(hum PRIVATE KF6::StatusNotifierItem Qt6::Widgets)
add_executable(tray_tests tests/tray_tests.cpp src/resources.qrc)
target_link_libraries(tray_tests PRIVATE hum_core KF6::StatusNotifierItem Qt6::Widgets Qt6::Test)
add_test(NAME tray_tests COMMAND dbus-run-session -- $<TARGET_FILE:tray_tests>)
set_tests_properties(tray_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
add_test(NAME hum_session COMMAND dbus-run-session -- bash ${CMAKE_SOURCE_DIR}/tests/session.sh $<TARGET_FILE:hum>)
set_tests_properties(hum_session PROPERTIES TIMEOUT 20)
find_program(LUA_EXECUTABLE NAMES lua lua5.4 lua5.3)
if(LUA_EXECUTABLE)
  add_test(NAME hypr_bindings COMMAND ${LUA_EXECUTABLE} tests/bindings.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
