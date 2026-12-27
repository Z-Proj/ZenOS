cmake_minimum_required(VERSION 3.21)
project(heimer LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
option(ZENOS "" OFF)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Svg Xml)

set(S ${HEIMER_SRC}/src)
file(GLOB_RECURSE APP_SOURCES ${S}/*.cpp ${S}/*.hpp)
list(FILTER APP_SOURCES EXCLUDE REGEX "/(contrib|unit_tests)/")

add_executable(heimer
    ${APP_SOURCES}
    ${S}/contrib/SimpleLogger/src/simple_logger.cpp
    ${S}/contrib/Argengine/src/argengine.cpp
    ${HEIMER_SRC}/meta.qrc
    ${HEIMER_SRC}/data/images/images.qrc
    ${HEIMER_SRC}/data/icons/icons.qrc)

target_include_directories(heimer PRIVATE
    ${S}
    ${S}/contrib/SimpleLogger/src
    ${S}/contrib/Argengine/src)

target_compile_definitions(heimer PRIVATE APPLICATION_NAME="Heimer" APPLICATION_VERSION="4.5.0")
target_link_libraries(heimer PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::Xml)

if(ZENOS)
    target_compile_definitions(heimer PRIVATE ZENOS)
    qt_import_plugins(heimer INCLUDE Qt6::QHarpIntegrationPlugin Qt6::QSvgPlugin Qt6::QSvgIconPlugin)
endif()
