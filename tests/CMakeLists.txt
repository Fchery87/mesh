# Standalone DSP tests use a vendored doctest header (MIT). SYSTEM keeps its
# own warnings out of our /W4 /WX gate while our test code stays strict.
add_library(mesh_doctest INTERFACE)
target_include_directories(mesh_doctest SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/third_party")

add_executable(mesh_dsp_tests
    dsp/main.cpp
    dsp/passthrough_tests.cpp
    dsp/ftz_tests.cpp
    dsp/sanitize_tests.cpp
)
target_link_libraries(mesh_dsp_tests PRIVATE mesh_dsp mesh_doctest)

add_executable(mesh_render
    render/main.cpp
    render/wav_io.cpp
    render/signal_gen.cpp
)
target_link_libraries(mesh_render PRIVATE mesh_dsp)

add_test(NAME mesh_dsp_tests COMMAND mesh_dsp_tests)

add_test(NAME mesh_render_smoke
    COMMAND mesh_render --signal sine --out "${CMAKE_CURRENT_BINARY_DIR}/smoke_sine.wav" --seconds 0.05
)

# 44.1 kHz is an explicit spec target; its Nyquist is below the default sweep end.
add_test(NAME mesh_render_smoke_44k1
    COMMAND mesh_render --signal sine --rate 44100 --out "${CMAKE_CURRENT_BINARY_DIR}/smoke_sine_44k1.wav" --seconds 0.05
)
add_test(NAME mesh_render_smoke_sweep_44k1
    COMMAND mesh_render --signal sweep --rate 44100 --out "${CMAKE_CURRENT_BINARY_DIR}/smoke_sweep_44k1.wav" --seconds 0.05
)

# Unhappy paths must fail loudly with a non-zero exit instead of crashing.
add_test(NAME mesh_render_rejects_unknown_signal
    COMMAND mesh_render --signal nope --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav"
)
set_tests_properties(mesh_render_rejects_unknown_signal PROPERTIES WILL_FAIL TRUE)

add_test(NAME mesh_render_rejects_missing_out
    COMMAND mesh_render --signal sine
)
set_tests_properties(mesh_render_rejects_missing_out PROPERTIES WILL_FAIL TRUE)

add_test(NAME mesh_render_rejects_missing_input
    COMMAND mesh_render --in "${CMAKE_CURRENT_BINARY_DIR}/does_not_exist.wav" --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav"
)
set_tests_properties(mesh_render_rejects_missing_input PROPERTIES WILL_FAIL TRUE)

# AGENTS.md boundary: dsp/ must stay free of JUCE headers.
add_test(NAME mesh_dsp_no_juce
    COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${PROJECT_SOURCE_DIR} -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_juce.cmake"
)
