#pragma once
#include <cstdint>

namespace copvr_game {
// Gameplay eligibility is published by the actor, then consumed once with the
// fresh compositor state. Controller sample age is deliberately not involved.
template<class Actor>
class BenchmarkFrameEligibility {
public:
    struct Sample { Actor* actor = nullptr; bool allowed = false; };
private:
    Actor* actor_ = nullptr;
    std::uint64_t frame_ = 0;
    bool eligible_ = false;
public:
    void publish(Actor& actor, std::uint64_t frame, bool eligible) {
        actor_ = &actor; frame_ = frame; eligible_ = eligible;
    }
    void clear(const Actor& actor) {
        if (actor_ == &actor) { actor_ = nullptr; eligible_ = false; }
    }
    Sample consume(std::uint64_t frame, bool focused, bool rendering, bool gameplay) {
        Sample result;
        if (actor_ && frame_ == frame) {
            result.actor = actor_;
            result.allowed = eligible_ && focused && rendering && gameplay;
        }
        actor_ = nullptr; eligible_ = false;
        return result;
    }
};
}
