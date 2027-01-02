cmake_minimum_required(VERSION 3.21)
project(keyflow VERSION 0.2.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Multimedia Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB keyflow_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM keyflow_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(keyflow_core STATIC ${keyflow_sources})
target_include_directories(keyflow_core PUBLIC src)
target_link_libraries(keyflow_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  Qt6::Multimedia
  PkgConfig::ALSA)
target_compile_options(keyflow_core PUBLIC -Wall -Wextra)

add_executable(keyflow src/main.cpp src/resources.qrc)
target_link_libraries(keyflow PRIVATE keyflow_core)
target_compile_definitions(keyflow PRIVATE KEYFLOW_VERSION="${PROJECT_VERSION}")

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(keyflow_tests tests/keyflow_tests.cpp src/resources.qrc)
target_link_libraries(keyflow_tests PRIVATE keyflow_core Qt6::Test)
add_test(NAME keyflow_tests COMMAND keyflow_tests)
set_tests_properties(keyflow_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS keyflow RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/keyflow.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/keyflow.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/keyflow)
