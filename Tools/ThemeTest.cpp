#include "../Source/UI/Theme/Theme.h"
#include "../Source/UI/Theme/OpenMixLookAndFeel.h"

#include <cstdio>

/**
    Theme and skin tests: the two independent appearance controls.

    The Palette struct is the single source of every colour in the design
    system. Its factory functions take a Skin enum; the two skins differ in
    their accent fields. The two themes differ in their greys. Any combination
    of theme and skin is available.

    Assertions only, no framework: this runs in CI as a plain exit code.
*/

namespace
{
    int failures = 0;

    void check (bool condition, const char* what)
    {
        if (! condition)
        {
            std::fprintf (stderr, "FAIL: %s\n", what);
            ++failures;
        }
    }
}

int main()
{
    using namespace omix;

    //=== Criterion 1: Light theme displays with a light appearance ==========
    {
        auto pal = Palette::light();

        // The chassis/panel background must be light (easy to read in bright
        // conditions) — brightness well above the midpoint.
        check (pal.graphite800.getBrightness() > 0.6f,
               "light theme: panel background is light");

        // Text must be dark-on-light for contrast.
        check (pal.slate100.getBrightness() < 0.3f,
               "light theme: primary text is dark");

        // The raised panel face must read as a surface, not a hole.
        check (pal.panelTop.getBrightness() > pal.wellTop.getBrightness(),
               "light theme: panel sits proud of wells");

        // The chassis must be at least as light as the panel.
        check (pal.chassisTop.getBrightness() >= pal.panelTop.getBrightness() - 0.05f,
               "light theme: chassis is light");
    }

    //=== Criterion 2: Dark theme displays with a dark appearance ===========
    {
        auto pal = Palette::dark();

        // The chassis/panel background must be dark (reduces glare).
        check (pal.graphite800.getBrightness() < 0.2f,
               "dark theme: panel background is dark");

        // Text must be light-on-dark for contrast.
        check (pal.slate100.getBrightness() > 0.7f,
               "dark theme: primary text is light");

        // Wells recede into the panel.
        check (pal.wellTop.getBrightness() < pal.panelTop.getBrightness(),
               "dark theme: wells recede into the panel");
    }

    //=== Criterion 3: Blue skin affects mix curve, A/B switch, highlights ===
    {
        auto copper = Palette::dark (Skin::copper);
        auto blue   = Palette::dark (Skin::blue);

        // The spectrum mix curve is drawn in dataPrimary (SpectrumView::
        // paintScopeWell, g.setColour (activePalette.dataPrimary)).
        // Copper's dominant channel is red; blue's is blue.
        check (copper.dataPrimary.getRed() > copper.dataPrimary.getBlue(),
               "copper skin: mix curve is warm (red-dominant)");
        check (blue.dataPrimary.getBlue() > blue.dataPrimary.getRed(),
               "blue skin: mix curve is cool (blue-dominant)");

        // The A/B switch's "A" half uses palette.copperBright (ABSwitch::
        // paint, drawHalf "A"). Same warm/cool split.
        check (copper.copperBright.getRed() > copper.copperBright.getBlue(),
               "copper skin: A/B accent is warm");
        check (blue.copperBright.getBlue() > blue.copperBright.getRed(),
               "blue skin: A/B accent is cool");

        // Primary UI highlights: ember (focus rings, glowing markers) and
        // copper (engaged buttons, illuminated values).
        check (copper.ember.getRed() > copper.ember.getBlue(),
               "copper skin: ember highlight is warm");
        check (blue.ember.getBlue() > blue.ember.getRed(),
               "blue skin: ember highlight is cool");

        check (copper.copper.getRed() > copper.copper.getBlue(),
               "copper skin: primary accent is warm");
        check (blue.copper.getBlue() > blue.copper.getRed(),
               "blue skin: primary accent is cool");
    }

    //=== Criterion 4: Changing theme preserves skin ========================
    {
        auto darkBlue = Palette::dark  (Skin::blue);
        auto lightBlue = Palette::light (Skin::blue);

        // Both share the blue accent — the skin survived the theme switch.
        check (darkBlue.dataPrimary.getBlue() > darkBlue.dataPrimary.getRed(),
               "dark->light: skin preserved (dark dataPrimary still blue)");
        check (lightBlue.dataPrimary.getBlue() > lightBlue.dataPrimary.getRed(),
               "dark->light: skin preserved (light dataPrimary still blue)");

        // But the greys changed: dark is dark, light is light.
        check (darkBlue.graphite800.getBrightness() < 0.2f,
               "dark->light: dark background stayed dark");
        check (lightBlue.graphite800.getBrightness() > 0.6f,
               "dark->light: light background is light");

        // Engaged-button accent carries through too.
        check (darkBlue.copperBright.getBlue() > darkBlue.copperBright.getRed(),
               "skin persists across theme: copperBright still blue (dark)");
        check (lightBlue.copperBright.getBlue() > lightBlue.copperBright.getRed(),
               "skin persists across theme: copperBright still blue (light)");
    }

    //=== Criterion 5: Changing skin preserves theme ========================
    {
        auto darkCopper = Palette::dark (Skin::copper);
        auto darkBlue   = Palette::dark (Skin::blue);

        // Both share the dark greys — the theme survived the skin switch.
        check (darkCopper.graphite800.getBrightness() < 0.2f,
               "copper->blue: theme preserved (copper background still dark)");
        check (darkBlue.graphite800.getBrightness() < 0.2f,
               "copper->blue: theme preserved (blue background still dark)");

        // Accent colours differ.
        check (darkCopper.dataPrimary.getRed() > darkCopper.dataPrimary.getBlue(),
               "copper skin: dark dataPrimary is warm");
        check (darkBlue.dataPrimary.getBlue() > darkBlue.dataPrimary.getRed(),
               "blue skin: dark dataPrimary is cool");

        // Same check for the light pair.
        auto lightCopper = Palette::light (Skin::copper);
        auto lightBlue2  = Palette::light (Skin::blue);

        check (lightCopper.graphite800.getBrightness() > 0.6f,
               "copper->blue light: theme preserved (copper background still light)");
        check (lightBlue2.graphite800.getBrightness() > 0.6f,
               "copper->blue light: theme preserved (blue background still light)");

        check (lightCopper.ember.getRed() > lightCopper.ember.getRed()
               || lightCopper.ember.getRed() >= lightCopper.ember.getBlue(),
               "copper skin light: ember is warm (or neutral)");
        check (lightBlue2.ember.getBlue() > lightBlue2.ember.getRed(),
               "blue skin light: ember is cool");
    }

    //=== OpenMixLookAndFeel integration ======================================
    {
        OpenMixLookAndFeel laf;
        const auto& pal = laf.getPalette();

        // Default is dark + copper.
        check (pal.graphite800.getBrightness() < 0.2f,
               "LaF default: dark theme");
        check (pal.copper.getRed() > pal.copper.getBlue(),
               "LaF default: copper skin");

        // Switch to light; skin must remain copper.
        laf.setTheme (Theme::light);
        check (laf.getPalette().graphite800.getBrightness() > 0.6f,
               "LaF setTheme(light): background is light");
        check (laf.getPalette().copper.getRed() >= laf.getPalette().copper.getBlue(),
               "LaF setTheme(light): skin still copper");

        // Switch to blue; theme must remain light.
        laf.setSkin (Skin::blue);
        check (laf.getPalette().dataPrimary.getBlue() > laf.getPalette().dataPrimary.getRed(),
               "LaF setSkin(blue): mix curve is blue");
        check (laf.getPalette().graphite800.getBrightness() > 0.6f,
               "LaF setSkin(blue): theme still light");

        // Switch back to dark; skin must remain blue.
        laf.setTheme (Theme::dark);
        check (laf.getPalette().graphite800.getBrightness() < 0.2f,
               "LaF setTheme(dark): background is dark again");
        check (laf.getPalette().dataPrimary.getBlue() > laf.getPalette().dataPrimary.getRed(),
               "LaF setTheme(dark): skin still blue");

        // Switch back to copper; theme must remain dark.
        laf.setSkin (Skin::copper);
        check (laf.getPalette().copper.getRed() > laf.getPalette().copper.getBlue(),
               "LaF setSkin(copper): accent is copper again");
        check (laf.getPalette().graphite800.getBrightness() < 0.2f,
               "LaF setSkin(copper): theme still dark");
    }

    if (failures == 0)
        std::printf ("themeTest: all checks passed\n");

    return failures == 0 ? 0 : 1;
}
