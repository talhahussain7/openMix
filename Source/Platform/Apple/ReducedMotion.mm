#include "ReducedMotion.h"

#if JUCE_MAC
 #include <AppKit/AppKit.h>
#endif

namespace omix
{

bool reducedMotionRequested()
{
   #if JUCE_MAC
    if (@available (macOS 10.12, *))
        return [[NSWorkspace sharedWorkspace] accessibilityDisplayShouldReduceMotion];
   #endif

    return false;
}

} // namespace omix
