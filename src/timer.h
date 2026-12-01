#pragma once

#include <cstdint>
#include <functional>
#include <optional>

namespace focus {

enum class EyeMode { random = 0, earlyChoice = 1 };

struct Timing {
    int eyeMin = 5;
    int eyeMax = 10;
    int breakMinutes = 50;
    int eyeRestSeconds = 10;
    int shortRestSeconds = 15;
    int idleMinutes = 120;
    int skipEyeMinutes = 5;
    int forceRestSeconds = 180;
    EyeMode eyeMode = EyeMode::earlyChoice;
    int eyeSkipLimit = 1;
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
    bool startEyeEarly(Seconds now);
    bool skipEyeRest(Seconds now, std::uint64_t event);
    void setEyeMode(EyeMode mode, Seconds now);
    void setEyeSkipLimit(int limit) { timing_.eyeSkipLimit = limit; }
    void setForceRestSeconds(int seconds) { timing_.forceRestSeconds = seconds; }
    void setRestDurations(int eyeSeconds, int shortSeconds);

    State state() const { return state_; }
    Reminder reminder() const { return reminder_; }
    Reminder restKind() const { return restKind_; }
    std::uint64_t eyeEvent() const { return eyeEvent_; }
    int eyeSkipsLeft(Seconds now) const;
    bool canStartEyeEarly(Seconds now) const;
    Seconds eyeRemaining(Seconds now) const;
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
    void beginRest(Reminder kind, Seconds now);
    void finishRest(Seconds now);
    void armEyeCycle(Seconds focus);
    void resolveEyeCycle(Seconds focus);
    bool eyeAllowed(Seconds focus) const;

    Timing timing_;
    std::function<int(int, int)> randomMinutes_;
    State state_ = State::paused;
    Reminder reminder_ = Reminder::none;
    Reminder restKind_ = Reminder::none;
    std::uint64_t eyeEvent_ = 0;
    std::int64_t skipRound_ = 1;
    int eyeSkipsUsed_ = 0;
    bool eyeCycleWaiting_ = false;
    Seconds accumulated_ = 0;
    Seconds started_ = 0;
    Seconds lastActivity_ = 0;
    Seconds nextEyeEarly_ = 0;
    Seconds nextEye_ = 0;
    Seconds nextBreak_ = 0;
    Seconds forceRestAt_ = 0;
    int pendingGraceSeconds_ = 0;
    Seconds restEnds_ = 0;
    bool resumeAfterRest_ = false;
    bool autoStopped_ = false;
};

}
