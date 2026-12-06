# Runs the GUI offscreen through tests/gui/smoke.run (see tests/CMakeLists.txt).
# Inputs: BIN, SCRIPT, WORK.
cmake_minimum_required(VERSION 3.21)

file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

# A career save at era 1, with money, so every screen is open.
file(WRITE ${WORK}/setup.in
    "{\"id\":1,\"cmd\":\"project.new\",\"args\":{\"path\":\"proj\"}}\n"
    "{\"id\":2,\"cmd\":\"career.start\"}\n"
    "{\"id\":3,\"cmd\":\"project.save\"}\n")
execute_process(COMMAND ${BIN} --headless INPUT_FILE ${WORK}/setup.in
    WORKING_DIRECTORY ${WORK} OUTPUT_VARIABLE out RESULT_VARIABLE rc)
if(NOT rc EQUAL 0 OR out MATCHES "\"ok\":false")
    message(FATAL_ERROR "setup failed (${rc}):\n${out}")
endif()
file(READ ${WORK}/proj/career.clack career)
string(REGEX REPLACE "\nera 0\n" "\nera 1\n" career "${career}")
string(REGEX REPLACE "\nmoney [0-9]+\n" "\nmoney 100000\n" career "${career}")
file(WRITE ${WORK}/proj/career.clack "${career}owned relay_kit\n")

set(ENV{SDL_VIDEO_DRIVER} offscreen)
set(ENV{SDL_AUDIO_DRIVER} dummy)
set(ENV{SDL_RENDER_DRIVER} software)
# Keep the software renderer off OpenGL (the offscreen driver has none on macOS).
set(ENV{SDL_FRAMEBUFFER_ACCELERATION} 0)
execute_process(COMMAND ${BIN} proj --frames 106 --run ${SCRIPT}
    WORKING_DIRECTORY ${WORK} OUTPUT_VARIABLE out ERROR_VARIABLE err RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "the GUI exited with ${rc}\n${out}${err}")
endif()
foreach(shot IN ITEMS desk board grants machines)
    if(NOT EXISTS ${WORK}/${shot}.bmp)
        message(FATAL_ERROR "no ${shot}.bmp\n${out}${err}")
    endif()
endforeach()
message(STATUS "${err}")
