# Unit tests: one runner, one CTest entry per suite.
add_executable(unit_tests
    unit/test_main.c
    unit/testlib.c
    unit/test_commands.c
    unit/test_jsonl.c
    unit/circuits.c
    unit/test_switch.c
    unit/test_relay.c
    unit/test_timing.c
    unit/test_chipfile.c
    unit/test_elaborate.c
    unit/test_testbench.c
    unit/test_router.c
    unit/test_project.c
    unit/test_career.c
    unit/test_eventq.c)
target_link_libraries(unit_tests PRIVATE clack_api clack_warnings)

foreach(suite IN ITEMS career chipfile commands elaborate eventq jsonl project relay router switch testbench timing)
    add_test(NAME unit.${suite} COMMAND unit_tests ${suite})
endforeach()

# Protocol tests: feed tests/protocol/<name>.in to `clackworks --headless` and
# compare stdout with <name>.expected. "@VERSION@" in an expected file stands
# for the current version, so version bumps don't break the tests.
file(GLOB protocol_cases CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/protocol/*.in)
foreach(case IN LISTS protocol_cases)
    get_filename_component(name ${case} NAME_WE)
    add_test(NAME protocol.${name}
        COMMAND ${CMAKE_COMMAND}
            -DBIN=$<TARGET_FILE:clackworks>
            -DINPUT=${case}
            -DEXPECTED=${CMAKE_CURRENT_SOURCE_DIR}/protocol/${name}.expected
            -DVERSION=${PROJECT_VERSION}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_protocol_test.cmake)
endforeach()

# The binary's own command-line behaviour.
add_test(NAME cli.version COMMAND clackworks --version)
set_tests_properties(cli.version PROPERTIES
    PASS_REGULAR_EXPRESSION "^clackworks ${PROJECT_VERSION}\r?\n$")
add_test(NAME cli.unknown_option COMMAND clackworks --bogus)
set_tests_properties(cli.unknown_option PROPERTIES WILL_FAIL TRUE)

# The GUI, offscreen, driven by a script through every screen.
if(CLACK_GUI)
    add_test(NAME gui.smoke
        COMMAND ${CMAKE_COMMAND}
            -DBIN=$<TARGET_FILE:clackworks>
            -DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/gui/smoke.run
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/gui_smoke
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_gui_smoke.cmake)
endif()
