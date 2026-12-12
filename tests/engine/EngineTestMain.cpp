// SPDX-License-Identifier: AGPL-3.0-only
// main() for the engine tests: JUCE and the one Tracktion Engine are created
// before Catch2 runs and destroyed in the right order afterwards (static
// objects would be destroyed after JUCE has shut down, which crashes).

#include "EngineTestHost.h"

#include <catch2/catch_session.hpp>

namespace
{
    aurora::engine::EngineHost* currentHost = nullptr;
}

aurora::engine::EngineHost& aurora::tests::getEngineHost()
{
    return *currentHost;
}

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    int result = 0;

    {
        // Own settings folder: scanning the test plug-in never touches AURORA's own list.
        aurora::engine::EngineHost::Options options;
        options.applicationName = "AURORA Tests";
        aurora::engine::EngineHost host (options);
        currentHost = &host;
        result = Catch::Session().run (argc, argv);
        currentHost = nullptr;
    }

    return result;
}
