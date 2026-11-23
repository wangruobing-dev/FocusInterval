#include "timer.h"

#include <cstdlib>
#include <iostream>

using namespace focus;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

Timer running(Timing timing, int eyeMinutes) {
    Timer timer(timing, [eyeMinutes](int, int) { return eyeMinutes; });
    timer.reset(timing, 0);
    timer.toggle(0);
    return timer;
}

int main() {
    Timing timing;
    timing.breakMinutes = 11;
    auto outside = running(timing, 5);
    outside.advance(359);
    check(outside.reminder() == Reminder::eye, "5:01 allows eye");
    auto boundary = running(timing, 5);
    boundary.advance(360);
    check(boundary.reminder() == Reminder::none, "5:00 skips eye");
    auto inside = running(timing, 5);
    inside.advance(361);
    check(inside.reminder() == Reminder::none, "4:59 skips eye");

    timing.breakMinutes = 10;
    timing.skipEyeMinutes = 0;
    auto timer = running(timing, 10);
    timer.advance(600);
    check(timer.reminder() == Reminder::shortBreak, "break wins on exact tie");
    timer.advance(601);
    check(timer.remaining(601) == -1, "negative countdown");
    timer.startRest(601);
    check(timer.state() == State::resting && timer.restRemaining(602) == 9, "manual rest");
    timer.advance(611);
    check(timer.state() == State::running && timer.elapsed(611) == 601, "resume after rest");
    check(timer.reminder() == Reminder::none, "break de-duplicated");
    timer.advance(1210);
    check(timer.reminder() == Reminder::shortBreak, "second negative cycle");
    check(timer.pendingGraceMinutes() == 3, "default grace is three minutes");
    timer.advance(1389);
    check(timer.state() == State::running, "default grace has one second left");
    timer.advance(1390);
    check(timer.state() == State::resting, "automatic rest");
    check(timer.restRemaining(1390) == 10, "full rest duration");

    timing.skipEyeMinutes = 5;
    auto secondCycle = running(timing, 5);
    secondCycle.advance(300);
    check(secondCycle.reminder() == Reminder::none, "initial skip");
    secondCycle.advance(600);
    secondCycle.startRest(600);
    secondCycle.advance(610);
    secondCycle.advance(910);
    check(secondCycle.reminder() == Reminder::none, "skip repeats past zero");

    timing.skipEyeMinutes = 0;
    auto pending = running(timing, 9);
    pending.advance(540);
    check(pending.reminder() == Reminder::eye, "zero disables lookahead");
    pending.advance(600);
    check(pending.reminder() == Reminder::shortBreak, "pending eye replaced");
    check(pending.nextWake(600) == 780, "replacement gets a full grace period");

    timing.forceRestMinutes = 2;
    auto custom = running(timing, 9);
    custom.advance(540);
    check(custom.pendingGraceMinutes() == 2, "eye reminder uses configured grace");
    custom.setForceRestMinutes(1);
    check(custom.elapsed(559) == 559 && custom.pendingGraceMinutes() == 2,
          "changing grace keeps focus and the current reminder's grace");
    custom.advance(600);
    check(custom.reminder() == Reminder::shortBreak && custom.pendingGraceMinutes() == 1,
          "replacement uses the newly configured grace");
    check(custom.nextWake(600) == 660, "background wake uses the configured deadline");
    custom.advance(659);
    check(custom.state() == State::running, "custom grace has one second left");
    custom.advance(660);
    check(custom.state() == State::resting, "custom grace expires at the deadline");

    auto paused = running(timing, 5);
    paused.toggle(10);
    check(paused.elapsed(100) == 10 && !paused.nextWake(100), "paused has no deadline");
    paused.toggle(100);
    check(paused.elapsed(105) == 15, "pause excluded");
    timing.idleMinutes = 30;
    auto idle = running(timing, 5);
    idle.activity(10);
    idle.advance(1810);
    check(idle.state() == State::paused && idle.takeAutoStopped(), "idle stops first");
    check(!idle.takeAutoStopped() && idle.reminder() == Reminder::none, "idle event consumed");
    auto slept = running(timing, 5);
    slept.advance(1250);
    check(slept.reminder() == Reminder::shortBreak, "catch up with one current reminder");
    slept.startRest(1250);
    slept.advance(1300);
    check(slept.elapsed(1300) == 1290, "rest ends at its deadline even after a delayed wake");
}
