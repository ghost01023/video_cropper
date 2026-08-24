cmake_minimum_required(VERSION 3.16)
set(PROJECT_NAME video_cropper)
project(${PROJECT_NAME} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_COMPILER_LAUNCHER ccache)
set(CMAKE_C_COMPILER_LAUNCHER ccache)

find_package(Qt6 REQUIRED COMPONENTS
    Widgets
    Quick
    Qml
    QmlIntegration
  )

qt_standard_project_setup()

# add_subdirectory(src/qml)
# qt_add_module( video_cropper )

# add_subdirectory(src/qml)

qt_add_executable(${PROJECT_NAME}
    src/main.cpp
    # src/backend.h
    # src/backend.cpp
    src/MpvPlayer.cpp
    src/MpvPlayer.h

    # src/backend.cpp
    # src/backend.h
    # src/mainwindow.cpp src/mainwindow.h
)

qt_policy(SET QTP0004 NEW)

set_target_properties(${PROJECT_NAME} PROPERTIES
    QT_QMLLINT_AUTO ON
    QT_QMLLINT_EXTRA_FLAGS "--warnings-are-errors"
)

qt_add_qml_module(${PROJECT_NAME}
  URI VideoCropper
  VERSION 1.0
  RESOURCE_PREFIX /qt/qml/

  QML_FILES
      src/Main.qml
      # src/content/Button.qml
  SOURCES
      src/backend.h
      src/backend.cpp
      src/cropcanvas.h
      src/cropcanvas.cpp
      src/mpvvideoitem.h
      src/mpvvideoitem.cpp
      # src/MpvPlayer.cpp
      # src/MpvPlayer.h
  # GENERATE_QMLTYPES
  )

target_include_directories(
    video_cropper
    PRIVATE src
)

find_package(PkgConfig REQUIRED)
pkg_check_modules(MPV REQUIRED IMPORTED_TARGET mpv)
pkg_check_modules(LIBAV REQUIRED IMPORTED_TARGET
    libavdevice
    libavfilter
    libavformat
    libavcodec
    libswresample
    libswscale
    libavutil
)

# message(STATUS "LIBAV_LIBRARIES=${LIBAV_LIBRARIES}")
# message(STATUS "LIBAV_LINK_LIBRARIES=${LIBAV_LINK_LIBRARIES}")

target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt6::Widgets
    Qt6::Quick
    Qt6::Qml
    Qt6::QmlIntegration
    PkgConfig::MPV
    PkgConfig::LIBAV
  )
