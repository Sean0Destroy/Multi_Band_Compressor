#include "PeakHover.h"

#include <cmath>

namespace tl::ui
{
void PeakHover::reset() noexcept
{
    currentState = State::Idle;
    startMs = 0.0;
    anchorPoint = {};
    targetPeak = {};
}

void PeakHover::begin (juce::Point<float> pointer, double nowMs, const Peak& peak) noexcept
{
    currentState = State::Pending;
    anchorPoint = pointer;
    startMs = nowMs;
    targetPeak = peak;
}

void PeakHover::update (std::optional<juce::Point<float>> pointer, double nowMs, std::optional<Peak> peak) noexcept
{
    if (! pointer.has_value() || ! peak.has_value() || ! (peak->hz > 0.0) || ! std::isfinite (nowMs))
    {
        reset();
        return;
    }

    if (currentState != State::Idle)
    {
        const bool moved = pointer->getDistanceFrom (anchorPoint) > jitterPx;
        const bool otherPeak = std::abs (std::log2 (peak->hz / targetPeak.hz)) > hysteresisOctaves;
        if (moved || otherPeak)
        {
            // A fresh dwell from here: nothing of the old one carries over.
            begin (*pointer, nowMs, *peak);
            return;
        }
        if (currentState == State::Pending && nowMs - startMs >= dwellMs)
            currentState = State::Visible;
        return;
    }

    begin (*pointer, nowMs, *peak);
}
} // namespace tl::ui
