# Runs one protocol test (see tests/CMakeLists.txt).
# Inputs: BIN, INPUT, EXPECTED, VERSION.

cmake_minimum_required(VERSION 3.21)

execute_process(
    COMMAND ${BIN} --headless
    INPUT_FILE ${INPUT}
    OUTPUT_VARIABLE actual
    ERROR_VARIABLE stderr_text
    RESULT_VARIABLE rc)

if(NOT rc EQUAL 0)
    message(FATAL_ERROR "clackworks --headless exited with ${rc}\n${stderr_text}")
endif()

file(READ ${EXPECTED} expected)
string(REPLACE "@VERSION@" "${VERSION}" expected "${expected}")
# Tolerate CRLF checkouts of the expected file; the binary itself must emit LF.
string(REPLACE "\r\n" "\n" expected "${expected}")

if(NOT actual STREQUAL expected)
    message(FATAL_ERROR "output differs from ${EXPECTED}\n--- expected\n${expected}--- actual\n${actual}")
endif()
