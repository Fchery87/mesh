# Fails the build if the standalone DSP core starts including JUCE or using
# juce:: symbols. Comments are stripped first, so explanatory prose such as
# "never use juce::X here" does not trip the guard.
file(GLOB_RECURSE dsp_sources
    "${SOURCE_ROOT}/dsp/*.h"
    "${SOURCE_ROOT}/dsp/*.hpp"
    "${SOURCE_ROOT}/dsp/*.c"
    "${SOURCE_ROOT}/dsp/*.cpp"
)

foreach(source IN LISTS dsp_sources)
    file(READ "${source}" contents)
    string(REGEX REPLACE "//[^\n]*" "" code "${contents}")
    string(REGEX REPLACE "/\\*.*\\*/" "" code "${code}")

    if(code MATCHES "#[ \t]*include[ \t]*[<\"][^>\"]*[Jj][Uu][Cc][Ee]")
        message(FATAL_ERROR "JUCE include found in standalone DSP source: ${source}")
    endif()
    if(code MATCHES "juce::")
        message(FATAL_ERROR "juce:: symbol found in standalone DSP source: ${source}")
    endif()
endforeach()

list(LENGTH dsp_sources source_count)
message(STATUS "Checked ${source_count} DSP sources for JUCE references")
