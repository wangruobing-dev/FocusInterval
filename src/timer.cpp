#include "timer.h"

#include <algorithm>
#include <utility>

namespace focus {

namespace {
constexpr Timer::Seconds secondsPerMinute = 60;
}

Timer::Timer(Timing timing, std::function<int(int, int)> randomMinutes)
    : randomMinutes_(std::move(randomMinutes)) {
    reset(timing, 0);
}

void Timer::reset(Timing timing, Seconds now) {
    timing_ = timing;
    state_ = State::paused;
    reminder_ = Reminder::none;
    pendingGraceSeconds_ = 0;
    accumulated_ = 0;
    started_ = now;
    lastActivity_ = now;
    restKind_ = Reminder::none;
    skipRound_ = 1;
    eyeSkipsUsed_ = 0;
    armEyeCycle(0);
    nextBreak_ = roundDuration();
    resumeAfterRest_ = false;
    autoStopped_ = false;
}

Timer::Seconds Timer::elapsed(Seconds now) const {
    return accumulated_ + (state_ == State::running ? now - started_ : 0);
}

Timer::Seconds Timer::remaining(Seconds now) const {
    return roundDuration() - elapsed(now) % roundDuration();
}

std::int64_t Timer::roundNumber(Seconds now) const {
    return elapsed(now) / roundDuration() + 1;
}

Timer::Seconds Timer::roundDuration() const {
    return timing_.breakMinutes * secondsPerMinute;
}

Timer::Seconds Timer::restRemaining(Seconds now) const {
    return state_ == State::resting ? std::max<Seconds>(0, restEnds_ - now) : 0;
}

void Timer::freeze(Seconds now) {
    accumulated_ = elapsed(now);
    state_ = State::paused;
}

void Timer::toggle(Seconds now) {
    if (state_ == State::running) {
        freeze(now);
    } else if (state_ == State::paused) {
        started_ = now;
        lastActivity_ = now;
        state_ = State::running;
    }
}

void Timer::activity(Seconds now) {
    lastActivity_ = now;
}

void Timer::showReminder(Reminder reminder, Seconds now) {
    if (reminder == Reminder::eye) ++eyeEvent_;
    reminder_ = reminder;
    pendingGraceSeconds_ = timing_.forceRestSeconds;
    forceRestAt_ = now + pendingGraceSeconds_;
}

void Timer::armEyeCycle(Seconds focus) {
    eyeCycleWaiting_ = false;
    nextEyeEarly_ = focus + timing_.eyeMin * secondsPerMinute;
    const int minutes = timing_.eyeMode == EyeMode::earlyChoice ? timing_.eyeMax :
                        randomMinutes_(timing_.eyeMin, timing_.eyeMax);
    nextEye_ = focus + minutes * secondsPerMinute;
}

void Timer::resolveEyeCycle(Seconds focus) {
    if (eyeCycleWaiting_) armEyeCycle(focus);
}

void Timer::setEyeMode(EyeMode mode, Seconds now) {
    if (timing_.eyeMode == mode) return;
    timing_.eyeMode = mode;
    if (reminder_ == Reminder::eye || restKind_ == Reminder::eye) {
        eyeCycleWaiting_ = true;
    } else {
        armEyeCycle(elapsed(now));
    }
}

bool Timer::eyeAllowed(Seconds focus) const {
    return nextBreak_ - focus > timing_.skipEyeMinutes * secondsPerMinute;
}

bool Timer::canStartEyeEarly(Seconds now) const {
    const auto focus = elapsed(now);
    return timing_.eyeMode == EyeMode::earlyChoice && state_ == State::running &&
           reminder_ == Reminder::none && !eyeCycleWaiting_ && eyeAllowed(focus) &&
           focus >= nextEyeEarly_ && focus < nextEye_;
}

Timer::Seconds Timer::eyeRemaining(Seconds now) const {
    return eyeCycleWaiting_ ? 0 : std::max<Seconds>(0, nextEye_ - elapsed(now));
}

int Timer::eyeSkipsLeft(Seconds now) const {
    const int used = skipRound_ == roundNumber(now) ? eyeSkipsUsed_ : 0;
    return std::max(0, timing_.eyeSkipLimit - used);
}

bool Timer::skipEyeRest(Seconds now, std::uint64_t event) {
    advance(now);
    if (event != eyeEvent_ || eyeSkipsLeft(now) == 0 ||
        (reminder_ != Reminder::eye && restKind_ != Reminder::eye)) return false;
    const auto round = roundNumber(now);
    if (skipRound_ != round) {
        skipRound_ = round;
        eyeSkipsUsed_ = 0;
    }
    ++eyeSkipsUsed_;
    if (restKind_ == Reminder::eye) {
        finishRest(now);
    } else {
        reminder_ = Reminder::none;
        pendingGraceSeconds_ = 0;
        resolveEyeCycle(elapsed(now));
    }
    return true;
}

bool Timer::startEyeEarly(Seconds now) {
    advance(now);
    if (!canStartEyeEarly(now)) return false;
    eyeCycleWaiting_ = true;
    ++eyeEvent_;
    beginRest(Reminder::eye, now);
    return true;
}

void Timer::startRest(Seconds now) {
    if (reminder_ != Reminder::none) beginRest(reminder_, now);
}

void Timer::beginRest(Reminder kind, Seconds now) {
    const auto duration = kind == Reminder::shortBreak ? timing_.shortRestSeconds : timing_.eyeRestSeconds;
    resumeAfterRest_ = state_ == State::running;
    freeze(now);
    state_ = State::resting;
    restKind_ = kind;
    reminder_ = Reminder::none;
    pendingGraceSeconds_ = 0;
    restEnds_ = now + duration;
}

void Timer::finishRest(Seconds now) {
    if (restKind_ == Reminder::eye) resolveEyeCycle(accumulated_);
    restKind_ = Reminder::none;
    state_ = State::paused;
    if (resumeAfterRest_) toggle(now);
}

void Timer::setRestDurations(int eyeSeconds, int shortSeconds) {
    timing_.eyeRestSeconds = eyeSeconds;
    timing_.shortRestSeconds = shortSeconds;
}

void Timer::advance(Seconds now) {
    if (state_ == State::resting) {
        if (now < restEnds_) {
            return;
        }
        finishRest(restEnds_);
    }

    if (state_ == State::running) {
        if (now - lastActivity_ >= timing_.idleMinutes * secondsPerMinute) {
            freeze(now);
            if (reminder_ == Reminder::eye) resolveEyeCycle(accumulated_);
            reminder_ = Reminder::none;
            pendingGraceSeconds_ = 0;
            autoStopped_ = true;
            return;
        }

        const Seconds focus = elapsed(now);
        if (focus >= nextBreak_) {
            nextBreak_ = roundNumber(now) * roundDuration();
            if (reminder_ != Reminder::shortBreak) {
                if (reminder_ == Reminder::eye) resolveEyeCycle(focus);
                showReminder(Reminder::shortBreak, now);
            }
        }

        if (!eyeCycleWaiting_ && focus >= nextEye_) {
            if (reminder_ == Reminder::none && eyeAllowed(focus)) {
                showReminder(Reminder::eye, now);
                eyeCycleWaiting_ = timing_.eyeMode == EyeMode::earlyChoice;
            }
            if (!eyeCycleWaiting_) armEyeCycle(focus);
        }
    }

    if (reminder_ != Reminder::none && now >= forceRestAt_) {
        startRest(now);
    }
}

std::optional<Timer::Seconds> Timer::nextWake(Seconds now) const {
    if (state_ == State::resting) {
        return restEnds_;
    }

    std::optional<Seconds> wake;
    if (reminder_ != Reminder::none) {
        wake = forceRestAt_;
    }
    if (state_ == State::running) {
        const Seconds focus = elapsed(now);
        Seconds nextEvent = std::min(now + nextBreak_ - focus,
                                     lastActivity_ + timing_.idleMinutes * secondsPerMinute);
        if (!eyeCycleWaiting_) nextEvent = std::min(nextEvent, now + nextEye_ - focus);
        if (timing_.eyeMode == EyeMode::earlyChoice && reminder_ == Reminder::none && eyeAllowed(focus)) {
            if (focus < nextEyeEarly_) {
                nextEvent = std::min(nextEvent, now + nextEyeEarly_ - focus);
            } else if (canStartEyeEarly(now)) {
                const auto cutoff = nextBreak_ - timing_.skipEyeMinutes * secondsPerMinute;
                nextEvent = std::min(nextEvent, now + cutoff - focus);
            }
        }
        wake = wake ? std::min(*wake, nextEvent) : nextEvent;
    }
    return wake;
}

bool Timer::takeAutoStopped() {
    return std::exchange(autoStopped_, false);
}

}
