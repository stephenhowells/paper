cmake_minimum_required(VERSION 3.21)
project(gazette LANGUAGES CXX)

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
file(GLOB gazette_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM gazette_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(gazette_core STATIC ${gazette_sources})
target_include_directories(gazette_core PUBLIC src)
target_link_libraries(gazette_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(gazette_core PUBLIC -Wall -Wextra)

add_executable(gazette src/main.cpp src/resources.qrc)
target_link_libraries(gazette PRIVATE gazette_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(gazette_tests tests/gazette_tests.cpp src/resources.qrc)
target_link_libraries(gazette_tests PRIVATE gazette_core Qt6::Test)
add_test(NAME gazette_tests COMMAND gazette_tests)
set_tests_properties(gazette_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# Checks against a real Miniflux (see the file's header). Built, but not run
# by ctest: CI has no server to point it at.
add_executable(gazette_live_tests tests/live_tests.cpp)
target_link_libraries(gazette_live_tests PRIVATE gazette_core Qt6::Test)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS gazette RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/gazette.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/gazette.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/gazette)
