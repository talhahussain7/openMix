#include "Fonts.h"

#include <BinaryData.h>

namespace omix::fonts
{

namespace
{
    // Weight axis values matching the roles in design §3.
    constexpr float weightRegular  = 400.0f;
    constexpr float weightMedium   = 500.0f;
    constexpr float weightSemiBold = 600.0f;

    // Tracking is expressed in em in the design doc; JUCE's extra kerning
    // factor is also a proportion of the font height, so the values carry
    // across unchanged.
    constexpr float trackingHeader = 0.18f;
    constexpr float trackingLabel  = 0.14f;

    /** The embedded faces, loaded once on first use, already pinned to the
        weight each role calls for.

        Two things force the caching. Creating a typeface parses the whole font
        file, and cloneWithVariableSettings is documented as uncached — calling
        it twice with the same settings hands back two distinct typefaces. Doing
        either per paint call would be an allocation on every frame.

        Note that the weight has to be applied to the *typeface*, not through
        FontOptions::withVariableSettings: that overload silently does nothing
        once FontOptions carries a typeface, which is exactly our case. */
    struct EmbeddedFaces
    {
        EmbeddedFaces()
        {
            chakraPetch = load (BinaryData::ChakraPetchSemiBold_ttf, BinaryData::ChakraPetchSemiBold_ttfSize);

            auto interTight = load (BinaryData::InterTight_ttf,    BinaryData::InterTight_ttfSize);
            auto interBase  = load (BinaryData::Inter_ttf,         BinaryData::Inter_ttfSize);
            auto monoBase   = load (BinaryData::JetBrainsMono_ttf, BinaryData::JetBrainsMono_ttfSize);

            interTightMedium   = atWeight (interTight, weightMedium);
            interTightSemiBold = atWeight (interTight, weightSemiBold);
            interRegular       = atWeight (interBase,  weightRegular);
            monoMedium         = atWeight (monoBase,   weightMedium);
        }

        juce::Typeface::Ptr chakraPetch;
        juce::Typeface::Ptr interTightMedium, interTightSemiBold;
        juce::Typeface::Ptr interRegular, monoMedium;

    private:
        static juce::Typeface::Ptr load (const char* data, int size)
        {
            auto face = juce::Typeface::createSystemTypefaceFor (data, (size_t) size);
            jassert (face != nullptr);   // an embedded font failed to parse
            return face;
        }

        static juce::Typeface::Ptr atWeight (const juce::Typeface::Ptr& face, float weight)
        {
            if (face == nullptr)
                return face;

            const juce::FontVariableSetting settings[] { { juce::FontFeatureTag ("wght"), weight } };

            if (auto clone = face->cloneWithVariableSettings (settings))
                return clone;

            jassertfalse;   // expected a variable font here
            return face;
        }
    };

    const EmbeddedFaces& faces()
    {
        static const EmbeddedFaces f;
        return f;
    }

    juce::Font sized (const juce::Typeface::Ptr& face, float height, float tracking)
    {
        juce::Font f { juce::FontOptions (face).withHeight (height * scale) };
        return juce::approximatelyEqual (tracking, 0.0f) ? f : f.withExtraKerningFactor (tracking);
    }
}

juce::Font brand (float height)
{
    // Chakra Petch has no variable build, so the SemiBold instance is the face.
    return juce::Font { juce::FontOptions (faces().chakraPetch).withHeight (height * scale) };
}

juce::Font sectionHeader (float height)
{
    return sized (faces().interTightSemiBold, height, trackingHeader);
}

juce::Font controlLabel (float height)
{
    return sized (faces().interTightMedium, height, trackingLabel);
}

juce::Font readout (float height)
{
    return sized (faces().monoMedium, height, 0.0f);
}

juce::Font body (float height)
{
    return sized (faces().interRegular, height, 0.0f);
}

} // namespace omix::fonts
