# Fails the build if the standalone DSP core starts including JUCE or using
# juce:: symbols. Matches real includes such as <juce_dsp/juce_dsp.h> and
# <JuceHeader.h>, not just the uppercase word in a comment.
file(GLOB_RECURSE dsp_sources
    "${SOURCE_ROOT}/dsp/*.h"
    "${SOURCE_ROOT}/dsp/*.hpp"
    "${SOURCE_ROOT}/dsp/*.c"
    "${SOURCE_ROOT}/dsp/*.cpp"
)

foreach(source IN LISTS dsp_sources)
    file(READ "${source}" contents)
    if(contents MATCHES "#[ \t]*include[ \t]*[<\"][^>\"]*[Jj][Uu][Cc][Ee]")
        message(FATAL_ERROR "JUCE include found in standalone DSP source: ${source}")
    endif()
    if(contents MATCHES "juce::")
        message(FATAL_ERROR "juce:: symbol found in standalone DSP source: ${source}")
    endif()
endforeach()

list(LENGTH dsp_sources source_count)
message(STATUS "Checked ${source_count} DSP sources for JUCE references")
