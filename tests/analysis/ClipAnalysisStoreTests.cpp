// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/ClipAnalysisStore.h"

#include <catch2/catch_test_macros.hpp>

using namespace aurora::analysis;

namespace
{
    TempoEstimate tempo (double bpm)
    {
        TempoEstimate t;
        t.status = AnalysisStatus::ok;
        t.bpm = bpm;
        t.confidence = 0.9;
        return t;
    }

    KeyEstimate key (int tonic, KeyMode mode)
    {
        KeyEstimate k;
        k.status = AnalysisStatus::ok;
        k.tonic = tonic;
        k.mode = mode;
        return k;
    }
}

TEST_CASE ("Clip analysis store keeps results for the analysed audio range", "[analysis][store]")
{
    ClipAnalysisStore store;
    int changes = 0;
    store.onChange = [&] { ++changes; };

    const AudioSourceRange range { "/music/loop.wav", 0.0, 8.0 };
    CHECK (store.get (1, range).state == ClipAnalysisState::notAnalysed);
    CHECK_FALSE (store.isWaitingFor (1, range));

    store.setAnalysing (1, range);
    CHECK (store.get (1, range).state == ClipAnalysisState::analysing);
    CHECK (store.isWaitingFor (1, range));

    store.setResult (1, range, tempo (120.0), key (9, KeyMode::minor));
    const auto a = store.get (1, range);
    CHECK (a.state == ClipAnalysisState::done);
    CHECK (a.tempo.bpm == 120.0);
    CHECK (a.key.name() == "A minor");
    CHECK_FALSE (store.isWaitingFor (1, range));
    CHECK (changes == 2);

    SECTION ("a trimmed clip or another file reads as not analysed")
    {
        CHECK (store.get (1, { "/music/loop.wav", 0.0, 4.0 }).state == ClipAnalysisState::notAnalysed);
        CHECK (store.get (1, { "/music/loop.wav", 1.0, 8.0 }).state == ClipAnalysisState::notAnalysed);
        CHECK (store.get (1, { "/music/other.wav", 0.0, 8.0 }).state == ClipAnalysisState::notAnalysed);
        CHECK (store.get (1, { "/music/loop.wav", 0.0004, 8.0004 }).state == ClipAnalysisState::done);
        CHECK (store.get (2, range).state == ClipAnalysisState::notAnalysed);
    }

    SECTION ("a result for an older range is not wanted once the clip is re-analysed")
    {
        const AudioSourceRange trimmed { "/music/loop.wav", 0.0, 4.0 };
        store.setAnalysing (1, trimmed);
        CHECK_FALSE (store.isWaitingFor (1, range));
        CHECK (store.isWaitingFor (1, trimmed));
    }

    SECTION ("failures keep their message")
    {
        store.setFailed (1, range, "file missing");
        CHECK (store.get (1, range).state == ClipAnalysisState::failed);
        CHECK (store.get (1, range).error == "file missing");

        store.setFailed (1, range, {});
        CHECK_FALSE (store.get (1, range).error.empty());
    }

    SECTION ("remove and clear")
    {
        store.setResult (2, range, tempo (90.0), key (0, KeyMode::major));
        store.remove (1);
        CHECK (store.get (1, range).state == ClipAnalysisState::notAnalysed);
        CHECK (store.get (2, range).state == ClipAnalysisState::done);

        const auto before = changes;
        store.remove (1);   // nothing to remove: no change
        CHECK (changes == before);

        store.clear();
        CHECK (store.get (2, range).state == ClipAnalysisState::notAnalysed);
        CHECK (changes == before + 1);
    }
}
