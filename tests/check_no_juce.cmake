# Fails the build if the standalone DSP core starts including JUCE.
file(GLOB_RECURSE dsp_sources
    "${SOURCE_ROOT}/dsp/*.h"
    "${SOURCE_ROOT}/dsp/*.hpp"
    "${SOURCE_ROOT}/dsp/*.c"
    "${SOURCE_ROOT}/dsp/*.cpp"
)

foreach(source IN LISTS dsp_sources)
    file(READ "${source}" contents)
    if(contents MATCHES "JUCE|juce::")
        message(FATAL_ERROR "JUCE reference found in standalone DSP source: ${source}")
    endif()
endforeach()

list(LENGTH dsp_sources source_count)
message(STATUS "Checked ${source_count} DSP sources for JUCE references")
