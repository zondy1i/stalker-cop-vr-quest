#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace copvr {
// Active-frame clock: menu/pause time and a stopped frame loop never create
// overdue catch-up work. The scheduler remains the authority for due ticks.
class AlifeSliceBudget {
    double anchor_ = 0., active_ = 0., frame_ = 28., began_ = 0., period_ = 300.;
    double estimate_ = 8., spent_ = 0.;
    bool anchored_ = false, previousActive_ = false;
public:
    static double switchSeconds(double microseconds, double monsterFactor) {
        return std::max(0., microseconds) * (1. - std::max(0., std::min(1., monsterFactor))) / 1000000.;
    }
    void frame(double monotonicMs, bool active) {
        const double delta = monotonicMs - anchor_;
        if (anchored_ && previousActive_ && active && delta >= 0. && delta <= 250.) {
            active_ += delta;
            frame_ = .9 * frame_ + .1 * std::max(8., std::min(50., delta));
        }
        anchor_ = monotonicMs;
        anchored_ = true;
        previousActive_ = active;
    }
    void begin(double periodMs) {
        began_ = active_;
        period_ = std::max(20., periodMs);
        spent_ = 0.;
    }
    double ageMs() const { return std::max(0., active_ - began_); }
    double activeMs() const { return active_; }
    double periodMs() const { return period_; }
    double spentMs() const { return spent_; }
    double estimatedMs() const { return estimate_; }
    void addWork(double milliseconds) { spent_ += std::max(0., milliseconds); }
    void completed() { estimate_ = std::max(.2, spent_); }
    void seed(double milliseconds) { estimate_ = std::max(.2, milliseconds); }
    bool deadline() const { return ageMs() + frame_ >= period_; }
    double budgetMs(double baseMs, std::size_t remaining, std::size_t initial) const {
        const double left = std::max(frame_, period_ - ageMs());
        const double frames = std::max(1., left / frame_);
        const double demand = estimate_ * double(remaining) / double(std::max(std::size_t(1), initial));
        return std::max(std::max(.2, baseMs), std::min(2., 1.35 * demand / frames));
    }
};
}
