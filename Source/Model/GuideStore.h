#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>

namespace omix
{

/** The six elements every guide set covers (ticket "Placement guides"): a
    fixed list rather than an open-ended one - the mock and the ticket both
    name exactly these six, and a set's zones are always indexed positionally
    against this list. */
constexpr int numGuideElements = 6;

inline const std::array<juce::String, numGuideElements>& guideElementNames()
{
    static const std::array<juce::String, numGuideElements> names
        { "KICK", "BASS", "SNARE", "CLAP", "HAT", "VOCAL" };
    return names;
}

/** One target zone: a frequency x level rectangle that says "put this
    element here" on the spectrum display. */
struct GuideZone
{
    float loHz = 20.0f, hiHz = 20000.0f;
    float loDb = -90.0f, hiDb = 0.0f;

    juce::var toVar() const
    {
        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("loHz", (double) loHz);
        obj->setProperty ("hiHz", (double) hiHz);
        obj->setProperty ("loDb", (double) loDb);
        obj->setProperty ("hiDb", (double) hiDb);
        return juce::var (obj.release());
    }

    static GuideZone fromVar (const juce::var& v)
    {
        GuideZone z;
        z.loHz = (float) (double) v.getProperty ("loHz", 20.0);
        z.hiHz = (float) (double) v.getProperty ("hiHz", 20000.0);
        z.loDb = (float) (double) v.getProperty ("loDb", -90.0);
        z.hiDb = (float) (double) v.getProperty ("hiDb", 0.0);
        return z;
    }
};

/** A named set of the six zones above, selected as a genre preset or saved
    by the user (ticket "Placement guides", spec's `GuideStore`). */
struct GuideSet
{
    juce::String name;
    std::array<GuideZone, numGuideElements> zones;
    bool builtIn = false;

    juce::var toVar() const
    {
        auto obj = std::make_unique<juce::DynamicObject>();
        obj->setProperty ("name", name);

        juce::Array<juce::var> zoneArray;
        for (auto& z : zones)
            zoneArray.add (z.toVar());
        obj->setProperty ("zones", zoneArray);

        return juce::var (obj.release());
    }

    static GuideSet fromVar (const juce::var& v)
    {
        GuideSet set;
        set.name = v.getProperty ("name", "Custom").toString();
        set.builtIn = false;

        if (auto* arr = v.getProperty ("zones", {}).getArray())
            for (int i = 0; i < juce::jmin (numGuideElements, arr->size()); ++i)
                set.zones[(size_t) i] = GuideZone::fromVar ((*arr)[i]);

        return set;
    }
};

/**
    Genre-selected placement guide sets (ticket "Placement guides", spec's
    `GuideStore`). Built-in sets ship in code; custom sets round-trip through
    JSON in the plugin's app-data folder. Message thread only - a UI concern,
    never touched from the audio thread.
*/
class GuideStore
{
public:
    GuideStore() : sets (builtInSets())
    {
        loadCustomSets();
    }

    int getNumSets() const noexcept { return sets.size(); }
    const GuideSet& getSet (int index) const { return sets.getReference (juce::jlimit (0, sets.size() - 1, index)); }

    int getSelectedSetIndex() const noexcept { return selectedSet; }
    void setSelectedSetIndex (int index) { selectedSet = juce::jlimit (0, sets.size() - 1, index); }

    int getSelectedElementIndex() const noexcept { return selectedElement; }
    void setSelectedElementIndex (int index) { selectedElement = juce::negativeAwareModulo (index, numGuideElements); }

    const GuideSet& getSelectedSet() const { return getSet (selectedSet); }
    const GuideZone& getSelectedZone() const { return getSelectedSet().zones[(size_t) selectedElement]; }

    /** Overwrites the zone for the current element in the current set - a
        drag reposition. Nothing is persisted until saveCurrentSetAsCustom()
        is called; a drag that's never saved just doesn't survive reselecting
        a different genre from disk on the next session. */
    void setSelectedZone (GuideZone zone)
    {
        sets.getReference (selectedSet).zones[(size_t) selectedElement] = zone;
    }

    /** Writes the current set to app-data JSON under `name`, becoming (or
        updating) a custom entry - "save the result as your own guide set". */
    void saveCurrentSetAsCustom (const juce::String& name)
    {
        auto copy = getSelectedSet();
        copy.name = name;
        copy.builtIn = false;

        for (int i = 0; i < sets.size(); ++i)
        {
            if (! sets.getReference (i).builtIn && sets.getReference (i).name == name)
            {
                sets.getReference (i) = copy;
                selectedSet = i;
                persistCustomSets();
                return;
            }
        }

        sets.add (copy);
        selectedSet = sets.size() - 1;
        persistCustomSets();
    }

    static juce::File customSetsFile()
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("openMix")
                   .getChildFile ("GuideSets.json");
    }

private:
    /** Frequency/level tables per genre, positionally matching
        guideElementNames(): KICK, BASS, SNARE, CLAP, HAT, VOCAL. "Modern Pop"
        matches the HTML mock's own zoneDefs exactly, so the gallery view's
        visual comparison holds for the default genre. */
    static juce::Array<GuideSet> builtInSets()
    {
        juce::Array<GuideSet> result;

        const auto makeSet = [] (const char* name, std::initializer_list<GuideZone> zones)
        {
            GuideSet set;
            set.name = name;
            set.builtIn = true;
            std::copy (zones.begin(), zones.end(), set.zones.begin());
            return set;
        };

        result.add (makeSet ("MODERN POP",
        {
            { 45.0f,   110.0f,  -30.0f, -12.0f },   // KICK
            { 60.0f,   260.0f,  -34.0f, -16.0f },   // BASS
            { 170.0f,  340.0f,  -36.0f, -18.0f },   // SNARE
            { 1100.0f, 3000.0f, -40.0f, -22.0f },   // CLAP
            { 6500.0f, 14000.0f,-46.0f, -28.0f },   // HAT
            { 280.0f,  4200.0f, -32.0f, -16.0f },   // VOCAL
        }));

        result.add (makeSet ("HIP HOP",
        {
            { 35.0f,   90.0f,   -22.0f,  -8.0f },   // KICK, sub-heavy
            { 45.0f,   200.0f,  -26.0f, -10.0f },   // BASS
            { 150.0f,  300.0f,  -34.0f, -18.0f },   // SNARE
            { 900.0f,  2600.0f, -38.0f, -22.0f },   // CLAP
            { 7000.0f, 15000.0f,-48.0f, -30.0f },   // HAT
            { 300.0f,  4000.0f, -34.0f, -18.0f },   // VOCAL
        }));

        result.add (makeSet ("ROCK",
        {
            { 55.0f,   130.0f,  -32.0f, -16.0f },   // KICK
            { 70.0f,   300.0f,  -36.0f, -20.0f },   // BASS
            { 180.0f,  400.0f,  -30.0f, -14.0f },   // SNARE, forward
            { 1300.0f, 3500.0f, -42.0f, -26.0f },   // CLAP
            { 6000.0f, 13000.0f,-44.0f, -28.0f },   // HAT
            { 350.0f,  5000.0f, -30.0f, -14.0f },   // VOCAL
        }));

        return result;
    }

    void loadCustomSets()
    {
        const auto file = customSetsFile();
        if (! file.existsAsFile())
            return;

        auto parsed = juce::JSON::parse (file);
        if (auto* arr = parsed.getArray())
            for (auto& v : *arr)
                sets.add (GuideSet::fromVar (v));
    }

    void persistCustomSets() const
    {
        juce::Array<juce::var> customArray;
        for (auto& set : sets)
            if (! set.builtIn)
                customArray.add (set.toVar());

        const auto file = customSetsFile();
        file.getParentDirectory().createDirectory();
        file.replaceWithText (juce::JSON::toString (juce::var (customArray)));
    }

    juce::Array<GuideSet> sets;
    int selectedSet = 0;
    int selectedElement = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (GuideStore)
};

} // namespace omix
