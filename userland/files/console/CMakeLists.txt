cmake_minimum_required(VERSION 3.21)
project(console LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(ZENOS "" OFF)

find_package(Qt6 6.7 REQUIRED COMPONENTS Core Gui Widgets)

set(QT_TW ${QTERMWIDGET_SRC}/lib)
set(QT_TR ${QTERMINAL_SRC}/src)

set(QTERMWIDGET_SRCS
    ${QT_TW}/BlockArray.cpp
    ${QT_TW}/ColorScheme.cpp
    ${QT_TW}/Emulation.cpp
    ${QT_TW}/Filter.cpp
    ${QT_TW}/History.cpp
    ${QT_TW}/HistorySearch.cpp
    ${QT_TW}/Hyperlink.cpp
    ${QT_TW}/KeyboardTranslator.cpp
    ${QT_TW}/konsole_wcwidth.cpp
    ${QT_TW}/kprocess.cpp
    ${QT_TW}/kpty.cpp
    ${QT_TW}/kptydevice.cpp
    ${QT_TW}/kptyprocess.cpp
    ${QT_TW}/Pty.cpp
    ${QT_TW}/qtermwidget.cpp
    ${QT_TW}/Screen.cpp
    ${QT_TW}/ScreenWindow.cpp
    ${QT_TW}/SearchBar.cpp
    ${QT_TW}/Session.cpp
    ${QT_TW}/ShellCommand.cpp
    ${QT_TW}/TerminalCharacterDecoder.cpp
    ${QT_TW}/TerminalDisplay.cpp
    ${QT_TW}/tools.cpp
    ${QT_TW}/Vt102Emulation.cpp
)

set(QTERMWIDGET_HDRS
    ${QT_TW}/Emulation.h
    ${QT_TW}/Filter.h
    ${QT_TW}/HistorySearch.h
    ${QT_TW}/kprocess.h
    ${QT_TW}/kptydevice.h
    ${QT_TW}/kptyprocess.h
    ${QT_TW}/Pty.h
    ${QT_TW}/qtermwidget.h
    ${QT_TW}/ScreenWindow.h
    ${QT_TW}/SearchBar.h
    ${QT_TW}/Session.h
    ${QT_TW}/TerminalDisplay.h
    ${QT_TW}/Vt102Emulation.h
)

qt6_wrap_ui(QTERMWIDGET_UI ${QT_TW}/SearchBar.ui)

file(CREATE_LINK ${QT_TW} ${CMAKE_CURRENT_BINARY_DIR}/qtermwidget6 SYMBOLIC)

add_library(qtermwidget6 STATIC ${QTERMWIDGET_SRCS} ${QTERMWIDGET_HDRS} ${QTERMWIDGET_UI})
target_include_directories(qtermwidget6 PUBLIC ${QT_TW} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(qtermwidget6
    PUBLIC
        QTERMWIDGET_STATIC_DEFINE
    PRIVATE
        "KB_LAYOUT_DIR=\":/qtermwidget/kb-layouts\""
        "COLORSCHEMES_DIR=\":/qtermwidget/color-schemes\""
        "TRANSLATIONS_DIR=\"/usr/share/qtermwidget6/translations\""
        HAVE_SYS_TIME_H
)
if(ZENOS)
    target_compile_definitions(qtermwidget6 PRIVATE ZENOS)
else()
    target_compile_definitions(qtermwidget6 PRIVATE HAVE_POSIX_OPENPT)
endif()
target_link_libraries(qtermwidget6 PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets)

set(QTERMINAL_SRCS
    ${QT_TR}/main.cpp
    ${QT_TR}/mainwindow.cpp
    ${QT_TR}/tabbar.cpp
    ${QT_TR}/tabwidget.cpp
    ${QT_TR}/termwidget.cpp
    ${QT_TR}/termwidgetholder.cpp
    ${QT_TR}/terminalconfig.cpp
    ${QT_TR}/properties.cpp
    ${QT_TR}/propertiesdialog.cpp
    ${QT_TR}/bookmarkswidget.cpp
    ${QT_TR}/fontdialog.cpp
    ${QT_TR}/dbusaddressable.cpp
    ${QT_TR}/tab-switcher.cpp
    ${QT_TR}/qterminalutils.cpp
    ${QT_TR}/third-party/qxtglobalshortcut.cpp
    ${QT_TW}/qtermwidget.qrc
    qxtglobalshortcut_zenos.cpp
    ${QT_TR}/icons.qrc
)

set(QTERMINAL_HDRS
    ${QT_TR}/qterminalapp.h
    ${QT_TR}/mainwindow.h
    ${QT_TR}/tabbar.h
    ${QT_TR}/tabwidget.h
    ${QT_TR}/termwidget.h
    ${QT_TR}/termwidgetholder.h
    ${QT_TR}/propertiesdialog.h
    ${QT_TR}/bookmarkswidget.h
    ${QT_TR}/fontdialog.h
    ${QT_TR}/tab-switcher.h
    ${QT_TR}/third-party/qxtglobalshortcut.h
)

qt6_wrap_ui(QTERMINAL_UI
    ${QT_TR}/forms/qterminal.ui
    ${QT_TR}/forms/propertiesdialog.ui
    ${QT_TR}/forms/bookmarkswidget.ui
    ${QT_TR}/forms/fontdialog.ui
)

add_executable(console ${QTERMINAL_SRCS} ${QTERMINAL_HDRS} ${QTERMINAL_UI})
target_include_directories(console PRIVATE ${QTERMINAL_SRC} ${QT_TR} ${QT_TR}/third-party ${CMAKE_CURRENT_BINARY_DIR})
target_compile_definitions(console PRIVATE
    "QTERMINAL_VERSION=\"2.5.0\""
    "APP_DIR=\"/usr/share/qterminal\""
    "TRANSLATIONS_DIR=\"/usr/share/qterminal/translations\""
)
target_link_libraries(console PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets qtermwidget6)
if(ZENOS)
    target_compile_definitions(console PRIVATE ZENOS)
    qt_import_plugins(console INCLUDE Qt6::QHarpIntegrationPlugin)
endif()
