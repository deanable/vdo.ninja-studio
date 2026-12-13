cmake_minimum_required(VERSION 3.22)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(vdoninja-studio VERSION ${PLUGIN_VERSION})

# Language standard is set per-target below (template defaults to C++17)

# Windows-specific compiler options from obs-plugintemplate
include(compilerconfig)
include(defaults)
include(helpers)

# Find OBS dependencies (auto-downloaded by buildspec via defaults -> buildspec)
find_package(libobs REQUIRED)
find_package(obs-frontend-api REQUIRED)

# Qt6 via prebuilt obs-deps (auto-downloaded by buildspec)
find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui)

# Find nlohmann/json (bundled with obs-deps)
find_path(NLOHMANN_JSON_INCLUDE_DIR nlohmann/json.hpp
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/.deps/obs-deps-2025-07-11-x64/include"
    NO_DEFAULT_PATH
)

# Plugin module
add_library(vdoninja-studio MODULE
    src/plugin-main.cpp
    src/core/RoomStateManager.cpp
    src/core/VdoBridge.cpp
    src/ui/DirectorDock.cpp
    src/sources/VdoGuestSource.cpp
)

# C++20 (compilerconfig resets to C++17; designated initializers require C++20 on MSVC)
set_target_properties(vdoninja-studio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

target_link_libraries(vdoninja-studio PRIVATE
    OBS::libobs
    OBS::obs-frontend-api
    Qt6::Widgets
    Qt6::Core
    Qt6::Gui
)

target_include_directories(vdoninja-studio PRIVATE src ${NLOHMANN_JSON_INCLUDE_DIR})

# C++20 required for designated initializers with MSVC
set_target_properties(vdoninja-studio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

# Generate plugin JSON metadata
set_target_properties_plugin(vdoninja-studio PROPERTIES OUTPUT_NAME "vdoninja-studio")

# Enable Qt MOC/UIC/RCC
set_target_properties(vdoninja-studio PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)