cmake_minimum_required(VERSION 3.20)

project(Nimbus
    VERSION 0.1.0
    DESCRIPTION "Le Nuage de Calavi - plan de controle Harmattan Cloud"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(NIMBUS_BUILD_CONSOLE "Build the Qt console" ON)
option(NIMBUS_BUILD_CHACAL "Build the local Chacal scenario generator" ON)
option(NIMBUS_BUILD_HOTES "Build the host simulator" ON)
option(NIMBUS_BUILD_TESTS "Build unit and integration tests" ON)
option(NIMBUS_WERROR "Treat warnings as errors" OFF)

add_compile_options(-Wall -Wextra)
if(NIMBUS_WERROR)
    add_compile_options(-Werror)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network Sql Test)
find_package(OpenSSL REQUIRED)

qt_standard_project_setup()

include(CTest)
enable_testing()

add_subdirectory(contracts)
add_subdirectory(nimbus-core)
if(NOT NIMBUS_BUILD_HOTES)
    message(FATAL_ERROR "The real API engine requires NIMBUS_BUILD_HOTES=ON")
endif()
add_subdirectory(hotes)
add_subdirectory(nimbus-api)
add_subdirectory(demonstration)

if(NIMBUS_BUILD_CONSOLE)
    add_subdirectory(nimbus-console)
endif()
if(NIMBUS_BUILD_CHACAL)
    add_subdirectory(chacal)
endif()
if(NIMBUS_BUILD_TESTS)
    add_subdirectory(tests)
endif()

message(STATUS "Nimbus ${PROJECT_VERSION} | ${CMAKE_BUILD_TYPE} | Qt ${Qt6_VERSION} | tests=${NIMBUS_BUILD_TESTS}")
