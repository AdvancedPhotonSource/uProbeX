# CMakeLists.txt -- Build system for the XRF-Maps
#
#Copyright (c) 2019, UChicago Argonne, LLC. All rights reserved.
#
#Copyright 2019. UChicago Argonne, LLC. This software was produced
#under U.S. Government contract DE-AC02-06CH11357 for Argonne National
#Laboratory (ANL), which is operated by UChicago Argonne, LLC for the
#U.S. Department of Energy. The U.S. Government has rights to use,
#reproduce, and distribute this software.  NEITHER THE GOVERNMENT NOR
#UChicago Argonne, LLC MAKES ANY WARRANTY, EXPRESS OR IMPLIED, OR
#ASSUMES ANY LIABILITY FOR THE USE OF THIS SOFTWARE.  If software is
#modified to produce derivative works, such modified software should
#be clearly marked, so as not to confuse it with the version available
#from ANL.
#
#Additionally, redistribution and use in source and binary forms, with
#or without modification, are permitted provided that the following
#conditions are met:
#
#    * Redistributions of source code must retain the above copyright
#      notice, this list of conditions and the following disclaimer.
#
#    * Redistributions in binary form must reproduce the above copyright
#      notice, this list of conditions and the following disclaimer in
#      the documentation and/or other materials provided with the
#      distribution.
#
#    * Neither the name of UChicago Argonne, LLC, Argonne National
#      Laboratory, ANL, the U.S. Government, nor the names of its
#      contributors may be used to endorse or promote products derived
#      from this software without specific prior written permission.
#
#THIS SOFTWARE IS PROVIDED BY UChicago Argonne, LLC AND CONTRIBUTORS
#"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
#LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
#FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL UChicago
#Argonne, LLC OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
#INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING,
#BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
#LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
#CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
#LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
#ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
#POSSIBILITY OF SUCH DAMAGE.


cmake_minimum_required(VERSION 4.0)

project(uProbeX)

#include(${PROJECT_SOURCE_DIR}/../XRF-Maps/build/XRF_MapsConfig.cmake)

#set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake/Modules/" ${PROJECT_SOURCE_DIR}/cmake ${PROJECT_SOURCE_DIR}/../XRF-Maps/build)
#set(CMAKE_PREFIX_PATH ${CMAKE_PREFIX_PATH} ${PROJECT_SOURCE_DIR}/../XRF-Maps/build )

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Add the XRF-Maps build directory to the default library search path
list(APPEND CMAKE_LIBRARY_PATH "${PROJECT_SOURCE_DIR}/../XRF-Maps/build")
link_directories("${PROJECT_SOURCE_DIR}/../XRF-Maps/build")

# The sibling XRF-Maps build tree is where XRF_MapsConfig.cmake is exported, so append it
# to the general package search path. An explicit -DXRF_Maps_DIR=... still wins, and so
# does anything earlier in CMAKE_PREFIX_PATH; this only provides the in-tree default.
list(APPEND CMAKE_PREFIX_PATH "${PROJECT_SOURCE_DIR}/../XRF-Maps/build")

option(BUILD_WITH_TIRPC "Build tripc library for libxrpc (RedHat 8)" OFF)

IF(UNIX)
  IF(BUILD_WITH_TIRPC)
    set(GCC_INCLUDE_DIR "/usr/include/tirpc/" CACHE PATH "include folder for xrpc (red hat)") 
    include_directories(${GCC_INCLUDE_DIR})
  ENDIF()
  set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR}/cmake/linux)
ENDIF()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

# If compiled on some intel mahcines this causes crashes so let user set it for compile.
# On MSVC these default to whatever XRF-Maps was built with (read from its CMakeCache.txt
# after find_package(XRF_Maps) below) so the SIMD arch matches across the library boundary.
option(AVX512 "Compule with arch AVX512 on MSVC" OFF)
option(AVX2 "Compule with arch AVX2 on MSVC" OFF)
option(AVX "Compule with arch AVX on MSVC" OFF)
option(SSE2 "Compule with arch SSE2 on MSVC" OFF)
option(MSVC_DEBUG_INFO_REL "Compule with debug info in Release build for MSVC" OFF)
option(BUILD_WITH_OPENCV_SUPPORT "Compule with opencv support for image segmentation" ON)
option(BUILD_WITH_PYTHON_SUPPORT "Build with Python/pybind11 embedding support (OFF produces a build with no Python runtime dependency)" ON)

# Get the Git commit hash
execute_process(
    COMMAND git rev-parse HEAD
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

execute_process(
    COMMAND git describe --exact-match --tags
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_TAG
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

# Define the header content
set(HEADER_CONTENT "#pragma once\n")
string(APPEND HEADER_CONTENT "#define GIT_COMMIT_HASH \"${GIT_HASH}\"\n")
string(APPEND HEADER_CONTENT "#define GIT_COMMIT_TAG \"${GIT_TAG}\"\n")

# Write the content to the header file
file(WRITE "${CMAKE_SOURCE_DIR}/src/core/git_hash.h" "${HEADER_CONTENT}")

IF (UNIX)
    set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} ${PROJECT_SOURCE_DIR}/cmake/linux)
ENDIF()

find_package(Threads)
find_package(hdf5 CONFIG REQUIRED)
find_package(netCDF CONFIG REQUIRED)
find_package(yaml-cpp CONFIG REQUIRED)
find_package(cppzmq CONFIG REQUIRED)
find_package(TIFF REQUIRED)
find_package(XRF_Maps CONFIG REQUIRED COMPONENTS libxrf_io libxrf_fit)
find_package(NLopt CONFIG REQUIRED)

# Python embedding via pybind11 (vendored copy from the sibling XRF-Maps checkout).
IF (BUILD_WITH_PYTHON_SUPPORT)
  add_definitions(-D_BUILD_WITH_PYTHON_SUPPORT)
  set(PYBIND11_FINDPYTHON ON)
  add_subdirectory(
      "${PROJECT_SOURCE_DIR}/../XRF-Maps/src/support/pybind11"
      "${CMAKE_CURRENT_BINARY_DIR}/pybind11"
  )
ENDIF()

IF (BUILD_WITH_OPENCV_SUPPORT)
  add_definitions(-D_BUILD_WITH_OPENCV)
  find_package(OpenCV CONFIG REQUIRED)
ENDIF()

if (libxrf_fit_FOUND)
  message("Found libxrf_fit")
endif()

if (libxrf_io_FOUND)
  message("Found libxrf_io")
endif()

# Several build options have to agree with the way XRF-Maps itself was compiled, so
# rather than requiring them to be set a second time here, read the values XRF-Maps was
# actually configured with from its build-tree CMakeCache.txt. XRF_Maps_DIR is the
# directory containing the exported XRF_MapsConfig.cmake, i.e. the XRF-Maps build dir.
IF(XRF_Maps_DIR AND EXISTS "${XRF_Maps_DIR}/CMakeCache.txt")
  file(STRINGS "${XRF_Maps_DIR}/CMakeCache.txt" _xrf_cache_lines)

  # On Windows/MSVC the SIMD arch (/arch:AVX, /arch:AVX2, ...) must match what XRF-Maps
  # was built with, otherwise code that crosses the library boundary can crash on
  # machines that lack the wider instruction set.
  IF(MSVC)
    foreach(_simd AVX512 AVX2 AVX SSE2)
      foreach(_line ${_xrf_cache_lines})
        IF("${_line}" MATCHES "^${_simd}:BOOL=(ON|TRUE|1)$")
          set(${_simd} ON)
          message(STATUS "Inheriting ${_simd}=ON from XRF-Maps build settings (${XRF_Maps_DIR}/CMakeCache.txt)")
        ENDIF()
      endforeach()
    endforeach()
  ENDIF()

  # The GPU_NNLS fit routine binds one GPU backend at compile time, selected by
  # _BUILD_WITH_METAL / _BUILD_WITH_CUDA. XRF-Maps sets those with add_definitions(),
  # which is directory scoped and so is not carried by the exported config: a consumer
  # that includes gpu_nnls_fit_routine.h would otherwise get the CPU-fallback view of a
  # library that was in fact built with a GPU backend. Inherit the option here instead.
  foreach(_gpu BUILD_WITH_METAL BUILD_WITH_CUDA)
    foreach(_line ${_xrf_cache_lines})
      IF("${_line}" MATCHES "^${_gpu}:BOOL=(ON|TRUE|1)$")
        set(${_gpu} ON)
        message(STATUS "Inheriting ${_gpu}=ON from XRF-Maps build settings (${XRF_Maps_DIR}/CMakeCache.txt)")
      ENDIF()
    endforeach()
  endforeach()

  # xraylib is built inside the XRF-Maps tree and linked into libxrf_fit PRIVATE, so it
  # is neither an exported target nor an installed one. Inherit the option from the
  # build actually being linked against: uProbeX needs to know whether the xraylib
  # backed branching ratios exist before it offers them in Preferences.
  foreach(_line ${_xrf_cache_lines})
    IF("${_line}" MATCHES "^BUILD_WITH_XRAYLIB:BOOL=(ON|TRUE|1)$")
      set(BUILD_WITH_XRAYLIB ON)
      message(STATUS "Inheriting BUILD_WITH_XRAYLIB=ON from XRF-Maps build settings (${XRF_Maps_DIR}/CMakeCache.txt)")
    ENDIF()
  endforeach()
ENDIF()

IF (BUILD_WITH_XRAYLIB)
  add_definitions(-D_BUILD_WITH_XRAYLIB)
  # BuildXraylib.cmake leaves libxrl in the XRF-Maps build root, next to the exported
  # config. A shared libxrf_fit has xraylib resolved inside it already, so this link is
  # only load bearing for a static XRF-Maps -- warn rather than fail a configure that
  # would have worked, and let the linker name the missing symbols if it does not.
  find_library(XRAYLIB_LIBRARY NAMES xrl PATHS "${XRF_Maps_DIR}" NO_DEFAULT_PATH)
  IF (XRAYLIB_LIBRARY)
    message(STATUS "Found xraylib: ${XRAYLIB_LIBRARY}")
  ELSE()
    message(WARNING "XRF-Maps reports BUILD_WITH_XRAYLIB=ON but libxrl was not found in ${XRF_Maps_DIR}. Build XRF-Maps first if this link fails on xraylib symbols.")
  ENDIF()
ENDIF()

IF (BUILD_WITH_METAL AND BUILD_WITH_CUDA)
  message(FATAL_ERROR "BUILD_WITH_METAL and BUILD_WITH_CUDA are mutually exclusive; the GPU_NNLS routine binds one backend at compile time")
ENDIF()

IF (BUILD_WITH_METAL)
  IF (NOT APPLE)
    message(FATAL_ERROR "BUILD_WITH_METAL requires an Apple platform")
  ENDIF()
  # libxrf_fit already propagates these frameworks through its interface; finding and
  # linking them here as well keeps the definition and the libraries it implies
  # travelling together.
  find_library(METAL_FRAMEWORK Metal REQUIRED)
  find_library(FOUNDATION_FRAMEWORK Foundation REQUIRED)
  add_definitions(-D_BUILD_WITH_METAL)
ENDIF()

IF (BUILD_WITH_CUDA)
  # Required rather than merely matching: the exported libxrf_fit interface names the
  # CUDA::cudart imported target, which does not exist in this project until CUDAToolkit
  # is found. uProbeX has no .cu sources of its own, so the CUDA language stays off.
  find_package(CUDAToolkit REQUIRED)
  add_definitions(-D_BUILD_WITH_CUDA)
ENDIF()

add_definitions(-D_BUILD_WITH_ZMQ)
add_definitions(-DZMQ_STATIC)

# Opitons for getting YouCompleteMe plugin working with this project
SET( CMAKE_EXPORT_COMPILE_COMMANDS ON )

IF( EXISTS "${CMAKE_CURRENT_BINARY_DIR}/compile_commands.json" )
  EXECUTE_PROCESS( COMMAND ${CMAKE_COMMAND} -E copy_if_different
    ${CMAKE_CURRENT_BINARY_DIR}/compile_commands.json
    ${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json
  )
ENDIF()

# Note: the normal variable CMAKE_PREFIX_PATH is appended to above for XRF-Maps, so test
# the cache entry here -- otherwise this hint about Qt would never be printed.
IF(NOT DEFINED CACHE{CMAKE_PREFIX_PATH})
  set(CMAKE_PREFIX_PATH CACHE PATH "")
  MESSAGE( "IF qt6-config.cmake is not found, set CMAKE_PREFIX_PATH = Qt root directory")
ENDIF()
add_definitions(-D_BUILD_WITH_QT)

find_package(Qt6 COMPONENTS Core Charts REQUIRED)
include_directories(${Qt6Charts_INCLUDES})
set(CMAKE_CXX_FLAGS "${Qt6Charts_EXECUTABLE_COMPILE_FLAGS}")

# Set a default build configuration if none is specified. 'Release' produces the smallest binaries
IF(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  message(STATUS "Setting build type to 'Release' as none was specified.")
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the type of build." FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release")
ENDIF()

include(CheckCXXCompilerFlag)

IF (CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CXX_COMPILER_ID MATCHES "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Intel")
  IF (NOT APPLE)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fopenmp")
  ELSE()
  set(CMAKE_C_FLAGS "${CMAKE_CXX_FLAGS} -D__APPLE__")
  ENDIF()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -D__Unix__  -fPIC -g")
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -D__Unix__  -fPIC")

  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -march=native")
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -march=native")
  set(CMAKE_INSTALL_RPATH "${CMAKE_INSTALL_RPATH}:$ORIGIN")
ENDIF()

  IF (AVX512)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /arch:AVX512")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /arch:AVX512")
  ELSEIF (AVX2)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /arch:AVX2")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /arch:AVX2")
  ELSEIF (AVX)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /arch:AVX")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /arch:AVX")
  ELSEIF (SSE2)
    set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} /arch:SSE2")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /arch:SSE2")
  ENDIF()

  IF(MSVC_DEBUG_INFO_REL)
    set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE} /Zi ")
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "${CMAKE_EXE_LINKER_FLAGS_RELEASE} /ASSEMBLYDEBUG /DEBUG:FULL")
  ENDIF()

# Compile with compiler warnings turned on
IF(MSVC)
  IF(CMAKE_CXX_FLAGS MATCHES "/W[0-4]")
    string(REGEX REPLACE "/W[0-4]" "/W4" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
  ELSE()
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /W4")
  ENDIF()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /DHDF5CPP_USEDLL /D_USE_MATH_DEFINES /DH5_BUILT_AS_DYNAMIC_LIB /D_HDF5USEDLL_ /DBUILDING_DLL /DXDR_HACK /DXDR_LE  /DNOMINMAX /openmp")
ELSEIF ("${CMAKE_CXX_COMPILER_ID}" MATCHES "Clang" OR "${CMAKE_CXX_COMPILER_ID}" MATCHES "GNU" OR "${CMAKE_CXX_COMPILER_ID}" MATCHES "Intel")
  #set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra")
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS} -Waddress -Warray-bounds=1 -Wbool-compare -Wbool-operation -Wcatch-value -Wchar-subscripts -Wcomment -Wduplicate-decl-specifier -Wenum-compare -Wformat -Wimplicit -Wimplicit-int -Wimplicit-function-declaration -Winit-self -Wlogical-not-parentheses -Wmain -Wmaybe-uninitialized -Wmemset-elt-size -Wmemset-transposed-args -Wmisleading-indentation -Wmissing-attributes -Wmissing-braces -Wmultistatement-macros -Wnarrowing -Wnonnull -Wnonnull-compare -Wopenmp-simd -Wparentheses -Wpointer-sign -Wreorder -Wrestrict -Wreturn-type -Wsequence-point -Wsign-compare -Wsizeof-pointer-div -Wsizeof-pointer-memaccess -Wstrict-aliasing -Wstrict-overflow=1 -Wswitch -Wtautological-compare -Wtrigraphs -Wuninitialized -Wunknown-pragmas -Wunused-function -Wunused-label -Wunused-value -Wunused-variable -Wvolatile-register-var")
ENDIF()

#zeromq include
include_directories(${ZeroMQ_INCLUDE_DIR})

#hdf5 include
include_directories(${HDF5_INCLUDE_DIRS})

# Include Eigen 
include_directories(${EIGEN3_INCLUDES})

# Include NetCDF 
include_directories(${NETCDF_INCLUDE_DIRS})

# Include XRF_Maps
include_directories(${XRF_Maps_DIR}/../src)
include_directories(${XRF_Maps_DIR}/../src/support/eigen-git-mirror)

# Include header files
include_directories(src)

file(GLOB_RECURSE PROJ_SRC ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

IF (NOT BUILD_WITH_PYTHON_SUPPORT)
  list(REMOVE_ITEM PROJ_SRC
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/PythonLoader.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/PythonRegionCaller.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/solver/PythonSolver.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/solver/PythonTransformer.cpp"
  )
ENDIF()

add_executable( ${PROJECT_NAME} ${PROJ_SRC} uProbeX.qrc )

set(CompilerFlags
  LIBRARY_OUTPUT_DIRECTORY LIBRARY_OUTPUT_DIRECTORY_RELEASE LIBRARY_OUTPUT_DIRECTORY_DEBUG
  RUNTIME_OUTPUT_DIRECTORY RUNTIME_OUTPUT_DIRECTORY_RELEASE RUNTIME_OUTPUT_DIRECTORY_DEBUG)

set_target_properties(uProbeX PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

foreach(CompilerFlag ${CompilerFlags})
  set_target_properties(uProbeX PROPERTIES ${CompilerFlag} ${PROJECT_SOURCE_DIR}/bin)
endforeach()




#qt_use_modules(uProbeX Core Widgets Gui)
IF (MSVC)
  set_target_properties(uProbeX PROPERTIES COMPILE_FLAGS "/D_WINSOCKAPI_")
  set_target_properties(uProbeX PROPERTIES COMPILE_FLAGS_RELEASE "/O2 /Qvec-report:2 /GL /MP /bigobj /Qansi-alias")
  set_target_properties(uProbeX PROPERTIES LINK_FLAGS "/LTCG")
  IF (BUILD_WITH_OPENCV_SUPPORT)
    target_link_libraries (uProbeX PRIVATE 
                        yaml-cpp::yaml-cpp
                        libzmq-static
            						ws2_32.lib
            						rpcrt4.lib
            						iphlpapi.lib
                        ${TIFF_LIBRARIES}
                        ${Qt6Core_LIBRARIES}
                        ${Qt6Charts_LIBRARIES}
                        opencv_core
                        opencv_imgcodecs
                        opencv_ml
                        opencv_dnn
                        opencv_flann
                        netCDF::netcdf
                        hdf5::hdf5-shared
                        cppzmq cppzmq-static
                        NLopt::nlopt
                        libxrf_fit
						            libxrf_io
                        ${CMAKE_THREAD_LIBS_INIT}
                        ws2_32.lib )
  ELSE()
    target_link_libraries (uProbeX PRIVATE 
                          yaml-cpp::yaml-cpp
                          libzmq-static
                          ws2_32.lib
                          rpcrt4.lib
                          iphlpapi.lib
                          ${TIFF_LIBRARIES}
                          ${Qt6Core_LIBRARIES}
                          ${Qt6Charts_LIBRARIES}
                          netCDF::netcdf
                          hdf5::hdf5-shared
                          cppzmq cppzmq-static
                          NLopt::nlopt
                          libxrf_fit
                          libxrf_io
                          ${CMAKE_THREAD_LIBS_INIT}
                          ws2_32.lib )
  ENDIF()

ELSEIF (UNIX)
  IF (${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
    set_target_properties(uProbeX PROPERTIES MACOSX_BUNDLE TRUE)
    set(MACOSX_BUNDLE_ICON_FILE mu512.icns)
    set(app_icon_macos "${CMAKE_CURRENT_SOURCE_DIR}/resources/mu512.icns")
    set_source_files_properties(${app_icon_macos} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    #qt_add_executable(${PROJECT_NAME} MACOSX_BUNDLE ../src/main.cpp ${app_icon_macos})
    #add_macos_entitlements( ${target_name}
    #ENTITLEMENTS com.apple.security.cs.allow-jit=true com.apple.security.cs.allow-unsigned-executable-memory=true)
    #code_sign_macos(${target_name}
    #IDENTITY "Mac Developer: Arthur Glowacki (X8A4DQ24YL)"
    #ENTITLEMENTS ${CMAKE_CURRENT_BINARY_DIR}/entitlements.plist # Path to the generated plist file
    #)
    set_target_properties(uProbeX PROPERTIES 
      XCODE_EMBED_FRAMEWORKS ${Qt6Core_LIBRARIES}
      XCODE_EMBED_FRAMEWORKS ${Qt6Charts_LIBRARIES}
      XCODE_EMBED_FRAMEWORKS_CODE_SIGN_ON_COPY ON)
  ENDIF()
  set_target_properties(uProbeX PROPERTIES COMPILE_FLAGS "-O2")
  IF (BUILD_WITH_OPENCV_SUPPORT)
    target_link_libraries (uProbeX PRIVATE
                        libzmq
                        yaml-cpp::yaml-cpp
                        ${TIFF_LIBRARIES}
                        ${Qt6Core_LIBRARIES}
                        ${Qt6Charts_LIBRARIES}
                        opencv_core
                        opencv_imgcodecs
                        opencv_ml
                        opencv_dnn
                        opencv_flann
                        netCDF::netcdf
                        cppzmq cppzmq-static
                        NLopt::nlopt
                        libxrf_fit
                        libxrf_io
                        ${CMAKE_THREAD_LIBS_INIT} )
  ELSE()
    target_link_libraries (uProbeX PRIVATE
                        libzmq
                        yaml-cpp::yaml-cpp
                        ${TIFF_LIBRARIES}
                        ${Qt6Core_LIBRARIES}
                        ${Qt6Charts_LIBRARIES}
                        netCDF::netcdf
                        cppzmq cppzmq-static
                        NLopt::nlopt
                        libxrf_fit
                        libxrf_io
                        ${CMAKE_THREAD_LIBS_INIT} )
  ENDIF()
ENDIF()

IF (BUILD_WITH_PYTHON_SUPPORT)
  target_link_libraries (uProbeX PRIVATE pybind11::embed)
ENDIF()

IF (BUILD_WITH_METAL)
  target_link_libraries (uProbeX PRIVATE ${METAL_FRAMEWORK} ${FOUNDATION_FRAMEWORK})
ENDIF()

IF (BUILD_WITH_CUDA)
  target_link_libraries (uProbeX PRIVATE CUDA::cudart)
ENDIF()

IF (BUILD_WITH_XRAYLIB AND XRAYLIB_LIBRARY)
  target_link_libraries (uProbeX PRIVATE ${XRAYLIB_LIBRARY})
ENDIF()
