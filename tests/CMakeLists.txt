# Standalone DSP tests use a vendored doctest header (MIT). SYSTEM keeps its
# own warnings out of our /W4 /WX gate while our test code stays strict.
add_library(mesh_doctest INTERFACE)
target_include_directories(mesh_doctest SYSTEM INTERFACE "${PROJECT_SOURCE_DIR}/third_party")

# Render-side code shared by the CLI and the tests, so the WAV parser and the
# interleaved->planar pipeline are regression-tested rather than trusted.
add_library(mesh_render_core STATIC
    render/pipeline.cpp
    render/reference_cell.cpp
    render/signal_gen.cpp
    render/wav_io.cpp
)
target_include_directories(mesh_render_core PUBLIC render)
target_link_libraries(mesh_render_core PUBLIC mesh_dsp)

add_executable(mesh_dsp_tests
    dsp/main.cpp
    dsp/passthrough_tests.cpp
    dsp/ftz_tests.cpp
    dsp/sanitize_tests.cpp
    dsp/pipeline_tests.cpp
    dsp/wav_io_tests.cpp
    dsp/var_mu_tests.cpp
    dsp/timing_tests.cpp
    dsp/ballistics_tests.cpp
    dsp/engine_ballistics_tests.cpp
    dsp/engine_oversampling_tests.cpp
    dsp/bench_tests.cpp
    dsp/gain_and_loudness_tests.cpp
    dsp/routing_and_sidechain_tests.cpp
    dsp/tone_chain_tests.cpp
    dsp/oversampler_tests.cpp
    dsp/ticket10_regression_tests.cpp
)
target_link_libraries(mesh_dsp_tests PRIVATE mesh_dsp mesh_render_core mesh_doctest)

add_executable(mesh_render render/main.cpp)
target_link_libraries(mesh_render PRIVATE mesh_render_core)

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
add_test(NAME mesh_render_varmu_smoke
    COMMAND mesh_render --signal sine --cell varmu --reduction-db 6 --out "${CMAKE_CURRENT_BINARY_DIR}/smoke_varmu.wav" --seconds 0.05
)

# Unhappy paths must fail with the documented code and message, not just any
# non-zero status (a crash would otherwise count as a pass).
function(mesh_expect_exit test_name expected_code needle)
    add_test(NAME ${test_name}
        COMMAND ${CMAKE_COMMAND}
            -DEXE=$<TARGET_FILE:mesh_render>
            "-DARGS=${ARGN}"
            -DEXPECT=${expected_code}
            "-DNEEDLE=${needle}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/expect_exit.cmake"
    )
endfunction()

mesh_expect_exit(mesh_render_rejects_unknown_signal 2 "unknown signal"
    --signal nope --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav")
mesh_expect_exit(mesh_render_rejects_missing_out 2 "out is required" --signal sine)
mesh_expect_exit(mesh_render_rejects_missing_input 3 "cannot open"
    --in "${CMAKE_CURRENT_BINARY_DIR}/does_not_exist.wav" --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav")
mesh_expect_exit(mesh_render_rejects_bad_rate 2 "rate must be"
    --signal sine --rate 123 --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav")
mesh_expect_exit(mesh_render_rejects_oversized_render 2 "512 MiB"
    --signal sine --rate 384000 --seconds 600 --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav")

# A corrupt WAV is the most common real-world bad input.
set(corrupt_wav "${CMAKE_CURRENT_BINARY_DIR}/corrupt.wav")
file(WRITE "${corrupt_wav}" "definitely not a RIFF wave file")
mesh_expect_exit(mesh_render_rejects_corrupt_input 3 "RIFF/WAVE"
    --in "${corrupt_wav}" --out "${CMAKE_CURRENT_BINARY_DIR}/unused.wav")

# AGENTS.md boundary: dsp/ must stay free of JUCE headers.
add_test(NAME mesh_dsp_no_juce
    COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${PROJECT_SOURCE_DIR} -P "${CMAKE_CURRENT_SOURCE_DIR}/check_no_juce.cmake"
)

# Python unit tests for the analysis math (timing resolution, dB helpers).
find_program(MESH_UV_EXECUTABLE uv)
if(MESH_UV_EXECUTABLE)
    add_test(NAME mesh_analysis_unit
        COMMAND ${MESH_UV_EXECUTABLE} run
            --project "${PROJECT_SOURCE_DIR}/tools/analysis"
            --locked --group dev pytest -q
            "${PROJECT_SOURCE_DIR}/tools/analysis/tests"
    )
    # End-to-end check that the step metric recovers a known 0.2 ms / 0.3 s
    # trajectory through the reference cell.
    add_test(NAME mesh_analysis_selftest
        COMMAND ${CMAKE_COMMAND} -E env
            MESH_RENDERER=$<TARGET_FILE:mesh_render>
            ${MESH_UV_EXECUTABLE} run
            --project "${PROJECT_SOURCE_DIR}/tools/analysis"
            --locked --group dev pytest -q
            "${PROJECT_SOURCE_DIR}/tools/analysis/tests/test_step_selftest.py"
    )
    # Run the full measurement rig against the built renderer; any spec
    # threshold failure fails the check suite.
    add_test(NAME mesh_analysis_report
        COMMAND ${CMAKE_COMMAND} -E env
            ${MESH_UV_EXECUTABLE} run
            --project "${PROJECT_SOURCE_DIR}/tools/analysis"
            --locked python
            "${PROJECT_SOURCE_DIR}/tools/analysis/analyze.py"
            --renderer $<TARGET_FILE:mesh_render>
            --quick
            --outdir "${CMAKE_CURRENT_BINARY_DIR}/analysis-report"
    )
    set_tests_properties(mesh_analysis_report PROPERTIES TIMEOUT 600)
else()
    message(STATUS "uv not found; skipping mesh_analysis_unit CTest")
endif()

# Headless JUCE AudioProcessor tests (no GUI) against the shared plugin core.
if(TARGET juce::juce_audio_utils)
    juce_add_console_app(mesh_plugin_tests PRODUCT_NAME "mesh_plugin_tests")
    target_sources(mesh_plugin_tests PRIVATE
        plugin/main.cpp
        plugin/plugin_tests.cpp
    )
    target_compile_definitions(mesh_plugin_tests PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
    )
    if(MSVC)
        target_compile_options(mesh_plugin_tests PRIVATE /WX-)
    endif()
    target_link_libraries(mesh_plugin_tests PRIVATE
        mesh_plugin_core
        mesh_doctest
        juce::juce_audio_utils
        juce::juce_gui_extra
    )
    add_test(NAME mesh_plugin_tests COMMAND mesh_plugin_tests)
else()
    message(STATUS "JUCE target unavailable; skipping mesh_plugin_tests")
endif()

# Optional pluginval v1.0.4 compliance run (strictness 10). The PowerShell
# helper pins and SHA-256-verifies the official Tracktion binary; the CTest is
# registered only when the binary has already been fetched.
find_program(MESH_PLUGINVAL_EXECUTABLE pluginval
    HINTS "${CMAKE_SOURCE_DIR}/build/tools/pluginval-1.0.4")
if(MESH_PLUGINVAL_EXECUTABLE)
    add_test(NAME mesh_pluginval
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass
                -File "${CMAKE_SOURCE_DIR}/scripts/run-pluginval.ps1"
                -Configuration $<CONFIG>
                -Strictness 10)
    set_tests_properties(mesh_pluginval PROPERTIES TIMEOUT 1800 LABELS "plugin")
else()
    message(STATUS "pluginval not found; skipping mesh_pluginval CTest (use scripts/run-pluginval.ps1)")
endif()
