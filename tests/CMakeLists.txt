# Unit tests: no tty needed (label "unit"). Integration: real tty / pty (label "integration").

function(kuchi_add_unit_test name)
  add_executable(${name} ${name}.c)
  target_link_libraries(${name} PRIVATE kuchi)
  # Tests exercise internals (parser, caps inference) through the private headers.
  target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/src)
  kuchi_configure_target(${name})
  add_test(NAME ${name} COMMAND ${name})
  set_tests_properties(${name} PROPERTIES LABELS unit)
endfunction()

kuchi_add_unit_test(test_input)
kuchi_add_unit_test(test_caps)
kuchi_add_unit_test(test_core)
target_compile_definitions(test_core PRIVATE
  KUCHI_EXPECT_MAJOR=${PROJECT_VERSION_MAJOR}
  KUCHI_EXPECT_MINOR=${PROJECT_VERSION_MINOR}
  KUCHI_EXPECT_PATCH=${PROJECT_VERSION_PATCH})

# POSIX pseudo-terminal integration test (runs the demo inside a pty). Linux only for now;
# the Windows console backend has no automated tty test (see docs/development.md).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND TARGET hello_alt_screen)
  add_executable(test_pty test_pty.c)
  kuchi_configure_target(test_pty)
  find_library(KUCHI_UTIL_LIBRARY util) # openpty(): separate libutil on glibc < 2.34
  if(KUCHI_UTIL_LIBRARY)
    target_link_libraries(test_pty PRIVATE ${KUCHI_UTIL_LIBRARY})
  endif()
  add_dependencies(test_pty hello_alt_screen)
  add_test(NAME test_pty COMMAND test_pty $<TARGET_FILE:hello_alt_screen>)
  set_tests_properties(test_pty PROPERTIES LABELS integration TIMEOUT 120)
endif()
