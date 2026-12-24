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

# obs-browser provides the browser_source type and CEF proc handlers.
# Find it when a find module is available.
find_package(obs-browser QUIET)

# Qt6 via prebuilt obs-deps (auto-downloaded by buildspec)
# Network is used by VdoBridge to call the VDO.Ninja remote API.
find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui Svg)

# Find nlohmann/json (bundled with obs-deps).
# Locate the obs-deps install directory instead of a hard-coded version.
set(OBS_DEPS_ROOT "")
file(GLOB OBS_DEPS_CANDIDATES
    "${CMAKE_CURRENT_SOURCE_DIR}/.deps/obs-deps-*"
    "${CMAKE_CURRENT_SOURCE_DIR}/.deps/obs-deps-qt6-*"
)
foreach(OBS_DEPS_CANDIDATE IN LISTS OBS_DEPS_CANDIDATES)
    if(EXISTS "${OBS_DEPS_CANDIDATE}/include")
        # Use a separate variable: CMake clears the foreach loop
        # variable itself after endforeach, so reuse would lose it.
        set(OBS_DEPS_ROOT "${OBS_DEPS_CANDIDATE}")
        break()
    endif()
endforeach()
if(NOT OBS_DEPS_ROOT)
    message(FATAL_ERROR "Could not locate the obs-deps install directory")
endif()
find_path(NLOHMANN_JSON_INCLUDE_DIR nlohmann/json.hpp
    PATHS "${OBS_DEPS_ROOT}/include"
    NO_DEFAULT_PATH
)
if(NOT NLOHMANN_JSON_INCLUDE_DIR)
    message(FATAL_ERROR "nlohmann/json.hpp not found in ${OBS_DEPS_ROOT}/include")
endif()

# Plugin module
add_library(vdoninja-studio MODULE
    src/plugin-main.cpp
    src/core/RoomStateManager.cpp
    src/core/VdoBridge.cpp
    src/core/LocalBridgeServer.cpp
    src/core/GuestRecorder.cpp
    src/core/FeedbackDetector.cpp
    src/ui/DirectorDock.cpp
    src/ui/DockIcons.cpp
    src/ui/icons.qrc
    src/ui/DirectorDockShows.cpp
    src/ui/DirectorDockFeedback.cpp
    src/ui/DirectorPreview.cpp
    src/ui/GuestWall.cpp
    src/sources/VdoGuestSource.cpp
    src/sources/VdoOutputSource.cpp
)

# C++20 (designated initializers require C++20 on MSVC)
set_target_properties(vdoninja-studio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)

target_link_libraries(vdoninja-studio PRIVATE
    OBS::libobs
    OBS::obs-frontend-api
    Qt6::Widgets
    Qt6::Core
    Qt6::Gui
    Qt6::Svg
    # Windows HTTPS stack: Qt in OBS has no TLS backend, so the API calls use
    # WinHTTP (src/core/WinHttpGet.hpp) instead of Qt Network.
    winhttp
    # Loopback HTTP server for the Director iframe bridge (LocalBridgeServer).
    ws2_32
    # BCryptGenRandom for the remote API key.
    bcrypt
)

# Link obs-browser when it was found.
if(TARGET OBS::obs-browser)
    target_link_libraries(vdoninja-studio PRIVATE OBS::obs-browser)
endif()

target_include_directories(vdoninja-studio PRIVATE src ${NLOHMANN_JSON_INCLUDE_DIR})

# Generate plugin JSON metadata
set_target_properties_plugin(vdoninja-studio PROPERTIES OUTPUT_NAME "vdoninja-studio")

# Enable Qt MOC/UIC/RCC
set_target_properties(vdoninja-studio PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)
