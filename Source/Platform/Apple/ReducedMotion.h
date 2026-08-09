#pragma once

namespace omix
{

/** True when the user has asked the system for less movement (macOS
    "Reduce motion" in Accessibility → Display).

    Spec §5 names `Desktop::isAnimationEnabled` for this; JUCE 9 no longer has
    it, so the platform preference is read directly instead. The one caller
    that cares is the oscilloscope's phosphor persistence — the meters and the
    live traces themselves are data, and are never suppressed.

    Cheap enough to call per frame: the macOS API is a cached property read. */
bool reducedMotionRequested();

} // namespace omix
