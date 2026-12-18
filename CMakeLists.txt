cmake_minimum_required(VERSION 3.16)

project(DrcomJLU VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network)

qt_add_executable(DrcomJLU
    WIN32
    MACOSX_BUNDLE
    main.cpp
    Drcom.cpp
    Drcom.h
    DrcomClient.cpp
    DrcomClient.h
    NavDialog.cpp
    NavDialog.h
    Platform.cpp
    Platform.h
    SecretStore.cpp
    SecretStore.h
    Drcom.ui
    Drcom.qrc
)

target_link_libraries(DrcomJLU PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
)

if(WIN32)
    target_link_libraries(DrcomJLU PRIVATE advapi32 crypt32)
endif()

set_target_properties(DrcomJLU PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "DrcomJLU"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.jlu.drcomjlu"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
)