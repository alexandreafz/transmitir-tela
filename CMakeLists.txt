cmake_minimum_required(VERSION 3.22)
project(transmitir-tela VERSION 0.1.10 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(ECM REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network DBus WaylandClient Svg)
find_package(KF6 REQUIRED COMPONENTS StatusNotifierItem Notifications DNSSD CoreAddons DBusAddons Crash)
find_package(KPipeWire REQUIRED)
find_package(PlasmaWaylandProtocols REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)

file(GLOB FONTES CONFIGURE_DEPENDS src/*.cpp)
add_executable(transmitir-tela ${FONTES} resources/recursos.qrc)

qt6_generate_wayland_protocol_client_sources(transmitir-tela
    FILES ${PLASMA_WAYLAND_PROTOCOLS_DIR}/zkde-screencast-unstable-v1.xml)

target_compile_definitions(transmitir-tela PRIVATE
    VERSAO="${PROJECT_VERSION}"
    QT_NO_KEYWORDS)

target_link_libraries(transmitir-tela PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::DBus Qt6::WaylandClient Qt6::Svg
    KF6::StatusNotifierItem KF6::Notifications KF6::DNSSD KF6::CoreAddons KF6::DBusAddons KF6::Crash
    K::KPipeWireRecord K::KPipeWire
    OpenSSL::Crypto PkgConfig::FFMPEG PkgConfig::PIPEWIRE)

install(TARGETS transmitir-tela RUNTIME DESTINATION bin)
install(FILES packaging/br.alexandre.transmitir-tela.desktop DESTINATION share/applications)

install(FILES packaging/transmitir-tela.notifyrc DESTINATION share/knotifications6)
install(FILES resources/transmitir-tela.svg DESTINATION share/icons/hicolor/scalable/apps)
install(FILES man/transmitir-tela.1 DESTINATION share/man/man1)
install(FILES man/transmitir-tela.pt_BR.1 DESTINATION share/man/pt_BR/man1 RENAME transmitir-tela.1)
