cmake_minimum_required(VERSION 3.20)

project(Kuchi VERSION 0.3.0 LANGUAGES C)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(KUCHI_IS_TOP_LEVEL ON)
else()
  set(KUCHI_IS_TOP_LEVEL OFF)
endif()

option(KUCHI_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(KUCHI_BUILD_TESTS "Build the Kuchi tests" ${KUCHI_IS_TOP_LEVEL})
option(KUCHI_BUILD_EXAMPLES "Build the Kuchi examples" ${KUCHI_IS_TOP_LEVEL})

# --- version: include/kuchi/kuchi.h must agree with project(VERSION) ------------------
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/include/kuchi/kuchi.h" _kuchi_ver_lines
     REGEX "^#define KUCHI_VERSION_(MAJOR|MINOR|PATCH) [0-9]+")
foreach(_part MAJOR MINOR PATCH)
  set(_hdr_${_part} "")
  foreach(_line IN LISTS _kuchi_ver_lines)
    if(_line MATCHES "^#define KUCHI_VERSION_${_part} ([0-9]+)")
      set(_hdr_${_part} "${CMAKE_MATCH_1}")
    endif()
  endforeach()
endforeach()
if(NOT "${_hdr_MAJOR}.${_hdr_MINOR}.${_hdr_PATCH}" STREQUAL "${PROJECT_VERSION}")
  message(FATAL_ERROR
    "KUCHI_VERSION_* in include/kuchi/kuchi.h (${_hdr_MAJOR}.${_hdr_MINOR}.${_hdr_PATCH}) "
    "does not match project(VERSION ${PROJECT_VERSION}) in CMakeLists.txt")
endif()

# --- library --------------------------------------------------------------------------
if(WIN32)
  set(KUCHI_PLATFORM_SOURCES src/kuchi_win_vt.c)
elseif(UNIX)
  set(KUCHI_PLATFORM_SOURCES src/kuchi_posix_tty.c)
else()
  message(FATAL_ERROR "Kuchi supports Windows (VT console) and POSIX ttys only")
endif()

add_library(kuchi STATIC
  src/kuchi_core.c
  src/kuchi_input.c
  src/kuchi_caps.c
  ${KUCHI_PLATFORM_SOURCES}
)
add_library(Kuchi::kuchi ALIAS kuchi)

target_include_directories(kuchi
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Shared by the library, tests and examples.
function(kuchi_configure_target tgt)
  set_target_properties(${tgt} PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
  )
  if(MSVC)
    target_compile_options(${tgt} PRIVATE /W4)
    target_compile_definitions(${tgt} PRIVATE _CRT_SECURE_NO_WARNINGS)
    if(KUCHI_WARNINGS_AS_ERRORS)
      target_compile_options(${tgt} PRIVATE /WX)
    endif()
  else()
    target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wpedantic)
    if(KUCHI_WARNINGS_AS_ERRORS)
      target_compile_options(${tgt} PRIVATE -Werror)
    endif()
  endif()
endfunction()

kuchi_configure_target(kuchi)

# --- install --------------------------------------------------------------------------
include(GNUInstallDirs)
install(TARGETS kuchi
  EXPORT KuchiTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT KuchiTargets
  NAMESPACE Kuchi::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Kuchi
)

# --- examples -------------------------------------------------------------------------
if(KUCHI_BUILD_EXAMPLES)
  add_executable(hello_alt_screen examples/hello_alt_screen.c)
  target_link_libraries(hello_alt_screen PRIVATE kuchi)
  kuchi_configure_target(hello_alt_screen)

  add_executable(confirm examples/confirm.c)
  target_link_libraries(confirm PRIVATE kuchi)
  kuchi_configure_target(confirm)
endif()

# --- tests ----------------------------------------------------------------------------
if(KUCHI_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
