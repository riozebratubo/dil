cmake_minimum_required(VERSION 3.16)
project(demo VERSION 1.2.3 LANGUAGES CXX)
find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2)
qt_add_executable(demo main.cpp)
qt_add_qml_module(demo
    URI demo
    VERSION 1.0
    QML_FILES qml/Main.qml qml/Shell.qml
set_source_files_properties(qml/Shell.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
)
