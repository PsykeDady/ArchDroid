# Install the minimal private KWin runtime produced by build-kwin-android.sh.
#
# This intentionally mirrors the KWin component entries CMake generated in
# build/src/cmake_install.cmake, but does not include top-level install files.
# Those files unconditionally visit documentation and helper targets that are
# deliberately not built for the experimental Anland compositor.
if(NOT DEFINED BUILD_DIR OR NOT IS_DIRECTORY "${BUILD_DIR}")
    message(FATAL_ERROR "BUILD_DIR must name the private KWin build directory")
endif()
if(NOT DEFINED INSTALL_PREFIX OR INSTALL_PREFIX STREQUAL "")
    message(FATAL_ERROR "INSTALL_PREFIX must name the private runtime prefix")
endif()

set(_kwin_build_bin "${BUILD_DIR}/bin")
set(_kwin_install_bin "${INSTALL_PREFIX}/bin")
set(_kwin_install_lib "${INSTALL_PREFIX}/lib")

foreach(_file kwin_wayland libkwin.so.6.7.5 libkwin.so.6 libkwin.so)
    if(NOT EXISTS "${_kwin_build_bin}/${_file}")
        message(FATAL_ERROR "required built KWin artifact is absent: ${_kwin_build_bin}/${_file}")
    endif()
endforeach()

file(INSTALL DESTINATION "${_kwin_install_lib}" TYPE SHARED_LIBRARY FILES
    "${_kwin_build_bin}/libkwin.so.6.7.5"
    "${_kwin_build_bin}/libkwin.so.6"
    "${_kwin_build_bin}/libkwin.so")
file(RPATH_CHANGE
    FILE "${_kwin_install_lib}/libkwin.so.6.7.5"
    OLD_RPATH ":::::::::::::::::::::::::::::::"
    NEW_RPATH "${_kwin_install_lib}")

file(INSTALL DESTINATION "${_kwin_install_bin}" TYPE EXECUTABLE FILES
    "${_kwin_build_bin}/kwin_wayland")
file(RPATH_CHANGE
    FILE "${_kwin_install_bin}/kwin_wayland"
    OLD_RPATH "${_kwin_build_bin}:"
    NEW_RPATH "${_kwin_install_lib}")

message(STATUS "Installed minimal independent KWin runtime in ${INSTALL_PREFIX}")
