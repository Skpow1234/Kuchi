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
kuchi_add_unit_test(test_open)
kuchi_add_unit_test(test_present)
kuchi_add_unit_test(test_input_limits)   # M2: parser caps, overlong ESC, truncation at every byte
kuchi_add_unit_test(test_poll)           # M2: kuchi_poll() through the read / clock / size hooks
kuchi_add_unit_test(test_restore)        # M2: the restore string every exit path writes
kuchi_add_unit_test(fuzz_input)          # M2: fuzz harness (fixed seed here; takes [bytes [seed]])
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

# kuchi_open_ex() integration: helper_open and examples/confirm run in a pty that is their
# CONTROLLING terminal while their stdin/stdout are /dev/null, a pipe or a file.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND TARGET confirm)
  add_executable(helper_open helper_open.c)
  target_link_libraries(helper_open PRIVATE kuchi)
  # The helper pokes KuchiTerm::in_sync (keys 's' / 'S') to simulate a frame in flight.
  target_include_directories(helper_open PRIVATE ${PROJECT_SOURCE_DIR}/src)
  kuchi_configure_target(helper_open)

  add_executable(test_pty_tty test_pty_tty.c)
  kuchi_configure_target(test_pty_tty)
  if(KUCHI_UTIL_LIBRARY)
    target_link_libraries(test_pty_tty PRIVATE ${KUCHI_UTIL_LIBRARY})
  else()
    find_library(KUCHI_UTIL_LIBRARY util)
    if(KUCHI_UTIL_LIBRARY)
      target_link_libraries(test_pty_tty PRIVATE ${KUCHI_UTIL_LIBRARY})
    endif()
  endif()
  add_dependencies(test_pty_tty helper_open confirm)
  add_test(NAME test_pty_tty COMMAND test_pty_tty $<TARGET_FILE:helper_open> $<TARGET_FILE:confirm>)
  set_tests_properties(test_pty_tty PROPERTIES LABELS integration TIMEOUT 180)

  # 0.4.0 (M2): crash / kill restore checklist, restore races and hostile input in a pty.
  add_executable(test_pty_kill test_pty_kill.c)
  kuchi_configure_target(test_pty_kill)
  if(KUCHI_UTIL_LIBRARY)
    target_link_libraries(test_pty_kill PRIVATE ${KUCHI_UTIL_LIBRARY})
  endif()
  add_dependencies(test_pty_kill helper_open)
  add_test(NAME test_pty_kill COMMAND test_pty_kill $<TARGET_FILE:helper_open>)
  set_tests_properties(test_pty_kill PROPERTIES LABELS integration TIMEOUT 300)

  # 0.3.0 capabilities in a pty with a controlled (cleared) environment: color level reported
  # by the demo, synchronized-update markers in the byte stream, cursor restore on every exit.
  add_executable(test_pty_caps test_pty_caps.c)
  kuchi_configure_target(test_pty_caps)
  if(KUCHI_UTIL_LIBRARY)
    target_link_libraries(test_pty_caps PRIVATE ${KUCHI_UTIL_LIBRARY})
  endif()
  add_dependencies(test_pty_caps helper_open hello_alt_screen)
  add_test(NAME test_pty_caps
           COMMAND test_pty_caps $<TARGET_FILE:hello_alt_screen> $<TARGET_FILE:helper_open>)
  set_tests_properties(test_pty_caps PROPERTIES LABELS integration TIMEOUT 240)
endif()
