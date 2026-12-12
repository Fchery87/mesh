# JUCE 9.0.6, pinned tag `9.0.6` (commit
# 654bdbc7a9db0dae90849b44abe91f339e9f0768), per ADR 0001. FetchContent keeps
# the framework out of the repository; the DSP core stays JUCE-free.
include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 9.0.6
    GIT_SHALLOW TRUE
    GIT_SUBMODULES_RECURSE TRUE
)
FetchContent_MakeAvailable(JUCE)

# Shared processor/parameter/state code, linked by the plugin wrapper and by the
# headless mesh_plugin_tests.
add_library(mesh_plugin_core STATIC
    src/FactoryPresets.cpp
    src/FactoryPresets.h
    src/ParameterLayout.cpp
    src/ParameterLayout.h
    src/PluginEditor.cpp
    src/PluginEditor.h
    src/PluginProcessor.cpp
    src/PluginProcessor.h
    src/ui/MeshLookAndFeel.cpp
    src/ui/MeshLookAndFeel.h
    src/ui/MeshPalette.h
    src/ui/MeshValueFormat.h
    src/ui/RotaryKnob.cpp
    src/ui/RotaryKnob.h
    src/ui/SegmentedControl.cpp
    src/ui/SegmentedControl.h
    src/ui/SetupDrawer.cpp
    src/ui/SetupDrawer.h
    src/ui/SidechainPlot.cpp
    src/ui/SidechainPlot.h
    src/ui/TelemetryPanel.cpp
    src/ui/TelemetryPanel.h
    src/ui/TogglePill.cpp
    src/ui/TogglePill.h
)
target_include_directories(mesh_plugin_core PUBLIC src)
target_compile_definitions(mesh_plugin_core PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
)
if(MSVC)
    # mesh_dsp propagates /W4 /WX; JUCE headers are external, so the shell keeps
    # warnings visible but not fatal.
    target_compile_options(mesh_plugin_core PRIVATE /WX-)
endif()
target_link_libraries(mesh_plugin_core PUBLIC
    mesh_dsp
    juce::juce_audio_utils
    juce::juce_gui_extra
)

juce_add_plugin(Mesh
    COMPANY_NAME "Mesh"
    PLUGIN_MANUFACTURER_CODE Mesh
    PLUGIN_CODE Msh1
    PRODUCT_NAME "Mesh"
    ICON_BIG "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/mesh-icon-big.png"
    ICON_SMALL "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/mesh-icon-small.png"
    FORMATS VST3 Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx
)
target_compile_definitions(Mesh PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)
target_link_libraries(Mesh PRIVATE mesh_plugin_core)
