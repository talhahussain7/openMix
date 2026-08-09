#pragma once

namespace omix
{

/**
    Auto-degrade from 60 fps to 30 fps if a UI timer keeps missing its frame
    budget. Self-contained so `PluginEditor` doesn't have to carry the running
    total and threshold logic itself - it just feeds `tick()` a delta and acts
    on the bool it gets back.
*/
class FrameBudgetTracker
{
public:
    /** Feed the elapsed time since the last frame. Returns true the moment
        the budget has been exceeded for long enough to warrant stepping down
        - true exactly once, on the transition. */
    bool tick (double deltaMs, double budgetMs = 12.0, double overBudgetThresholdMs = 2000.0) noexcept
    {
        if (! runningAt60fps)
            return false;

        overBudgetMs = deltaMs > budgetMs ? overBudgetMs + deltaMs : 0.0;

        if (overBudgetMs > overBudgetThresholdMs)
        {
            runningAt60fps = false;
            return true;
        }

        return false;
    }

    bool isRunningAt60fps() const noexcept { return runningAt60fps; }

private:
    double overBudgetMs = 0.0;
    bool runningAt60fps = true;
};

} // namespace omix
