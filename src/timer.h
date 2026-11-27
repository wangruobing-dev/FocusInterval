#pragma once

#include <cstdint>
#include <functional>
#include <optional>

namespace focus {

struct Timing {
    int eyeMin = 5;
    int eyeMax = 10;
    int breakMinutes = 50;
    int eyeRestSeconds = 10;
    int shortRestSeconds = 15;
    int idleMinutes = 120;
    int skipEyeMinutes = 5;
    int forceRestSeconds = 180;
};

enum class State { paused, running, resting };
enum class Reminder { none, eye, shortBreak };

// All clock values and durations passed to this class are seconds.
class Timer {
public:
    using Seconds = std::int64_t;

    Timer(Timing timing, std::function<int(int, int)> randomMinutes);
    void reset(Timing timing, Seconds now);
    void toggle(Seconds now);
    void activity(Seconds now);
    void advance(Seconds now);
    void startRest(Seconds now);
    void setForceRestSeconds(int seconds) { timing_.forceRestSeconds = seconds; }
    void setRestDurations(int eyeSeconds, int shortSeconds);

    State state() const { return state_; }
    Reminder reminder() const { return reminder_; }
    int pendingGraceSeconds() const { return pendingGraceSeconds_; }
    Seconds elapsed(Seconds now) const;
    Seconds remaining(Seconds now) const;
    std::int64_t roundNumber(Seconds now) const;
    Seconds restRemaining(Seconds now) const;
    std::optional<Seconds> nextWake(Seconds now) const;
    bool takeAutoStopped();

private:
    Seconds roundDuration() const;
    void freeze(Seconds now);
    void showReminder(Reminder reminder, Seconds now);

    Timing timing_;
    std::function<int(int, int)> randomMinutes_;
    State state_ = State::paused;
    Reminder reminder_ = Reminder::none;
    Seconds accumulated_ = 0;
    Seconds started_ = 0;
    Seconds lastActivity_ = 0;
    Seconds nextEye_ = 0;
    Seconds nextBreak_ = 0;
    Seconds forceRestAt_ = 0;
    int pendingGraceSeconds_ = 0;
    Seconds restEnds_ = 0;
    bool resumeAfterRest_ = false;
    bool autoStopped_ = false;
};

}
