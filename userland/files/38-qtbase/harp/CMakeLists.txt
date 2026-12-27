if(NOT HARP_USERLAND)
    return()
endif()

qt_internal_add_plugin(QHarpIntegrationPlugin
    OUTPUT_NAME qharp
    PLUGIN_TYPE platforms
    DEFAULT_IF "harp" IN_LIST QT_QPA_PLATFORMS
    SOURCES main.cpp
    INCLUDE_DIRECTORIES ${HARP_USERLAND}/include
    LIBRARIES Qt::Core Qt::CorePrivate Qt::Gui Qt::GuiPrivate Qt::FbSupportPrivate
)
qt_internal_extend_target(QHarpIntegrationPlugin CONDITION QT_FEATURE_egl AND QT_FEATURE_opengl
    DEFINES HARP_EGL
)
