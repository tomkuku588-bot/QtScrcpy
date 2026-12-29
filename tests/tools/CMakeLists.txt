cmake_minimum_required(VERSION 3.19)
project(ToolTests LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_CXX_STANDARD 11)
if(MSVC)
    add_compile_options(/utf-8)
endif()
find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Core)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Network Test)
set(app "${CMAKE_CURRENT_SOURCE_DIR}/../../QtScrcpy")
include("${app}/tools.cmake")
add_executable(tool_stub stub.cpp)
target_link_libraries(tool_stub PRIVATE Qt${QT_VERSION_MAJOR}::Gui)
add_executable(tool_tests
    test_tools.cpp
    ${app}/res/res.qrc
    ${QC_TOOL_SOURCES}
    ${app}/util/config.cpp
)
add_dependencies(tool_tests tool_stub)
target_include_directories(tool_tests PRIVATE ${app}/lan ${app}/batch ${app}/ui ${app}/util)
target_link_libraries(tool_tests PRIVATE Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
if(TARGET Qt${QT_VERSION_MAJOR}::GuiPrivate)
    target_link_libraries(tool_tests PRIVATE Qt${QT_VERSION_MAJOR}::GuiPrivate)
endif()
enable_testing()
add_test(NAME tools COMMAND tool_tests)
set_tests_properties(tools PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
