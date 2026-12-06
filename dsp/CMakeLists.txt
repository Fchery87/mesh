add_library(mesh_dsp STATIC
    src/ftz.cpp
    src/koren_curve.cpp
    src/loudness_meter.cpp
    src/mesh_engine.cpp
    src/oversampler.cpp
    src/output_stage.cpp
    src/sidechain_eq.cpp
    src/timing_network.cpp
    src/transformer.cpp
    src/var_mu_cell.cpp
)

target_include_directories(mesh_dsp PUBLIC include)
target_compile_features(mesh_dsp PUBLIC cxx_std_20)
target_link_libraries(mesh_dsp PUBLIC mesh_build_flags)

# The standalone DSP core must never see a JUCE header (AGENTS.md boundary).
# This is enforced by the mesh_dsp_no_juce CTest in tests/.
