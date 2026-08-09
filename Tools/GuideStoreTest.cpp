/*
    GuideStore checks (ticket "Placement guides").

    A saved custom guide set has to come back byte-for-byte the same values
    it went in with, since the drawn zone reads straight off this data with
    no further correction. Exit code is the result.
*/

#include "../Source/Model/GuideStore.h"

#include <cstdio>
#include <cstdlib>

namespace
{
    int failures = 0;

    void check (bool condition, const juce::String& what)
    {
        std::printf ("%s  %s\n", condition ? "pass" : "FAIL", what.toRawUTF8());
        if (! condition)
            ++failures;
    }
}

int main()
{
    // Isolate this run's app-data file from any real install's saved sets.
    const auto testFile = omix::GuideStore::customSetsFile();
    testFile.deleteFile();

    {
        omix::GuideStore store;

        check (store.getNumSets() >= 3, "ships with built-in genre sets");
        check (store.getSelectedSet().builtIn, "starts on a built-in set");

        // Move the KICK zone (element 0) somewhere identifiable, then save.
        store.setSelectedElementIndex (0);

        omix::GuideZone moved;
        moved.loHz = 41.0f;
        moved.hiHz = 123.0f;
        moved.loDb = -28.5f;
        moved.hiDb = -9.25f;
        store.setSelectedZone (moved);

        store.saveCurrentSetAsCustom ("Round Trip Test");

        check (! store.getSelectedSet().builtIn, "saved set is not marked built-in");
        check (store.getSelectedSet().name == "Round Trip Test", "saved set keeps its given name");
    }

    // A fresh store re-reads the file from disk - this is the actual
    // round-trip: the values above have to survive a JSON write and parse.
    {
        omix::GuideStore store;

        auto found = false;

        for (int i = 0; i < store.getNumSets(); ++i)
        {
            const auto& set = store.getSet (i);
            if (set.name != "Round Trip Test")
                continue;

            found = true;
            const auto& kick = set.zones[0];

            check (juce::exactlyEqual (kick.loHz, 41.0f),   "loHz round-trips");
            check (juce::exactlyEqual (kick.hiHz, 123.0f),  "hiHz round-trips");
            check (juce::exactlyEqual (kick.loDb, -28.5f),  "loDb round-trips");
            check (juce::exactlyEqual (kick.hiDb, -9.25f),  "hiDb round-trips");
        }

        check (found, "custom set persists across a fresh GuideStore instance");
    }

    testFile.deleteFile();
    testFile.getParentDirectory().deleteRecursively();

    std::printf ("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
