#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

int main(int argc, char** argv) {
    juce::ScopedJuceInitialiser_GUI initialiser;
    doctest::Context context;
    context.applyCommandLine(argc, argv);
    return context.run();
}
