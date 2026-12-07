#pragma once

#include <juce_graphics/juce_graphics.h>

#include <optional>

namespace tl::ui
{
/** Dwell logic of the spectrum's peak call-out. Pure state machine: no components, no clock of
    its own. The owner calls `update` with the pointer, a monotonic time in milliseconds and the
    peak currently found under the pointer, and `reset` for every event that must cancel a dwell
    (leaving the plot, a mouse press, a band under the pointer, a tab change, a resize).

    Idle -> Pending (pointer over a peak) -> Visible (after `dwellMs` of continuous hover). The
    dwell is measured from the ANCHOR, the pointer position where it started; a pointer further
    than `jitterPx` from the anchor, a different peak or a vanished peak ends it. */
class PeakHover
{
public:
    enum class State { Idle, Pending, Visible };

    struct Peak
    {
        double hz = 0.0;
        float db = -120.0f;
    };

    static constexpr double dwellMs = 1000.0;
    static constexpr float jitterPx = 6.0f;
    static constexpr double hysteresisOctaves = 1.0 / 6.0;

    /** `pointer` is empty when the pointer does not qualify (outside the plot, over a band, a
        drag in progress); `peak` is empty when no peak qualifies near it. Either one resets. */
    void update (std::optional<juce::Point<float>> pointer, double nowMs, std::optional<Peak> peak) noexcept;

    void reset() noexcept;

    State state() const noexcept { return currentState; }
    bool isVisible() const noexcept { return currentState == State::Visible; }
    /** The peak the dwell is on (Pending and Visible); its frequency stays fixed until a reset. */
    const Peak& target() const noexcept { return targetPeak; }
    juce::Point<float> anchor() const noexcept { return anchorPoint; }

private:
    void begin (juce::Point<float> pointer, double nowMs, const Peak& peak) noexcept;

    State currentState = State::Idle;
    juce::Point<float> anchorPoint;
    double startMs = 0.0;
    Peak targetPeak;
};
} // namespace tl::ui
