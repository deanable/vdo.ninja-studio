# CMake Windows defaults module

include_guard(GLOBAL)

# Enable find_package targets to become globally available targets
set(CMAKE_FIND_PACKAGE_TARGETS_GLOBAL TRUE)

include(buildspec)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
  # $ENV{ALLUSERSPROFILE} is a backslashed Windows path (e.g. C:\ProgramData).
  # If the backslash reaches the generated cmake_install.cmake, the line
  # set(CMAKE_INSTALL_PREFIX "C:\ProgramData/...") fails to parse because
  # '\P' is an invalid CMake escape. Normalize to forward slashes first.
  set(_vdoninja_allusers "$ENV{ALLUSERSPROFILE}")
  string(REPLACE "\\" "/" _vdoninja_allusers "${_vdoninja_allusers}")
  set(
    CMAKE_INSTALL_PREFIX
    "${_vdoninja_allusers}/obs-studio/plugins"
    CACHE STRING
    "Default plugin installation directory"
    FORCE
  )
  unset(_vdoninja_allusers)
endif()