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
    pendingGraceMinutes_ = 0;
    accumulated_ = 0;
    started_ = now;
    lastActivity_ = now;
    nextEye_ = randomMinutes_(timing_.eyeMin, timing_.eyeMax) * secondsPerMinute;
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
    reminder_ = reminder;
    pendingGraceMinutes_ = timing_.forceRestMinutes;
    forceRestAt_ = now + pendingGraceMinutes_ * secondsPerMinute;
}

void Timer::startRest(Seconds now) {
    if (state_ == State::resting) {
        return;
    }
    const auto duration = reminder_ == Reminder::shortBreak ? timing_.shortRestSeconds : timing_.eyeRestSeconds;
    resumeAfterRest_ = state_ == State::running;
    freeze(now);
    state_ = State::resting;
    reminder_ = Reminder::none;
    pendingGraceMinutes_ = 0;
    restEnds_ = now + duration;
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
        state_ = State::paused;
        if (resumeAfterRest_) {
            toggle(restEnds_);
        }
    }

    if (state_ == State::running) {
        if (now - lastActivity_ >= timing_.idleMinutes * secondsPerMinute) {
            freeze(now);
            reminder_ = Reminder::none;
            pendingGraceMinutes_ = 0;
            autoStopped_ = true;
            return;
        }

        const Seconds focus = elapsed(now);
        if (focus >= nextBreak_) {
            nextBreak_ = roundNumber(now) * roundDuration();
            if (reminder_ != Reminder::shortBreak) {
                showReminder(Reminder::shortBreak, now);
            }
        }

        if (focus >= nextEye_) {
            const Seconds skipDistance = timing_.skipEyeMinutes * secondsPerMinute;
            if (reminder_ == Reminder::none && nextBreak_ - focus > skipDistance) {
                showReminder(Reminder::eye, now);
            }
            nextEye_ = focus + randomMinutes_(timing_.eyeMin, timing_.eyeMax) * secondsPerMinute;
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
        const Seconds nextEvent = std::min({
            now + nextEye_ - focus,
            now + nextBreak_ - focus,
            lastActivity_ + timing_.idleMinutes * secondsPerMinute,
        });
        wake = wake ? std::min(*wake, nextEvent) : nextEvent;
    }
    return wake;
}

bool Timer::takeAutoStopped() {
    return std::exchange(autoStopped_, false);
}

}
