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
    check(timer.roundNumber(0) == 1 && timer.roundNumber(599) == 1 &&
          timer.remaining(0) == 600 && timer.remaining(599) == 1, "first round counts down");
    timer.advance(600);
    check(timer.reminder() == Reminder::shortBreak, "break wins on exact tie");
    check(timer.roundNumber(600) == 2 && timer.remaining(600) == 600,
          "countdown restarts at the round boundary");
    timer.advance(601);
    check(timer.remaining(601) == 599, "next round counts down");
    timer.startRest(601);
    check(timer.state() == State::resting && timer.restRemaining(602) == 14, "manual short break defaults to 15 seconds");
    check(timer.roundNumber(610) == 2 && timer.remaining(610) == 599, "rest freezes the countdown");
    timer.advance(616);
    check(timer.state() == State::running && timer.elapsed(616) == 601, "resume after rest");
    check(timer.reminder() == Reminder::none, "break de-duplicated");
    timer.advance(1215);
    check(timer.reminder() == Reminder::shortBreak && timer.roundNumber(1215) == 3 &&
          timer.remaining(1215) == 600,
          "second break restarts the countdown");
    check(timer.pendingGraceSeconds() == 180, "default grace is three minutes");
    timer.advance(1394);
    check(timer.state() == State::running, "default grace has one second left");
    timer.advance(1395);
    check(timer.state() == State::resting, "automatic rest");
    check(timer.restRemaining(1395) == 15, "automatic short break defaults to 15 seconds");

    auto eye = running(timing, 1);
    eye.advance(60);
    check(eye.reminder() == Reminder::eye, "eye reminder due");
    eye.startRest(60);
    check(eye.restRemaining(60) == 10, "eye rest defaults to 10 seconds");
    eye.setRestDurations(120, 45);
    check(eye.restRemaining(61) == 9, "saving durations keeps the active rest deadline");
    eye.advance(70);
    eye.advance(130);
    check(eye.reminder() == Reminder::eye, "next eye reminder due");
    eye.advance(310);
    check(eye.state() == State::resting && eye.restRemaining(310) == 120,
          "automatic eye rest uses configured duration");

    timing.skipEyeMinutes = 5;
    auto secondCycle = running(timing, 5);
    secondCycle.advance(300);
    check(secondCycle.reminder() == Reminder::none, "initial skip");
    secondCycle.advance(600);
    secondCycle.startRest(600);
    secondCycle.advance(615);
    secondCycle.advance(915);
    check(secondCycle.reminder() == Reminder::none, "skip repeats past zero");

    timing.skipEyeMinutes = 0;
    auto pending = running(timing, 9);
    pending.advance(540);
    check(pending.reminder() == Reminder::eye, "zero disables lookahead");
    pending.advance(600);
    check(pending.reminder() == Reminder::shortBreak, "pending eye replaced");
    check(pending.nextWake(600) == 780, "replacement gets a full grace period");

    timing.forceRestSeconds = 75;
    auto custom = running(timing, 9);
    custom.advance(540);
    check(custom.pendingGraceSeconds() == 75, "eye reminder uses configured grace");
    custom.setForceRestSeconds(17);
    check(custom.elapsed(559) == 559 && custom.pendingGraceSeconds() == 75,
          "changing grace keeps focus and the current reminder's grace");
    custom.advance(600);
    check(custom.reminder() == Reminder::shortBreak && custom.pendingGraceSeconds() == 17,
          "replacement uses the newly configured grace");
    check(custom.nextWake(600) == 617, "background wake uses the configured deadline");
    custom.advance(616);
    check(custom.state() == State::running, "custom grace has one second left");
    custom.setRestDurations(120, 45);
    custom.advance(617);
    check(custom.state() == State::resting && custom.restRemaining(617) == 45,
          "short break uses its configured duration when the grace expires");

    Timing immediate = timing;
    immediate.forceRestSeconds = 0;
    auto instantEye = running(immediate, 1);
    instantEye.advance(60);
    check(instantEye.state() == State::resting && instantEye.reminder() == Reminder::none &&
          instantEye.restRemaining(60) == 10 && instantEye.nextWake(60) == 70,
          "zero grace starts eye rest without exposing a pending reminder");
    auto instantBreak = running(immediate, 10);
    instantBreak.advance(600);
    check(instantBreak.state() == State::resting && instantBreak.reminder() == Reminder::none &&
          instantBreak.restRemaining(600) == 15, "zero grace keeps the short break priority on a tie");

    auto paused = running(timing, 5);
    paused.toggle(10);
    check(paused.elapsed(100) == 10 && !paused.nextWake(100), "paused has no deadline");
    check(paused.roundNumber(1000) == 1 && paused.remaining(1000) == 590, "pause freezes the round");
    paused.toggle(100);
    check(paused.elapsed(105) == 15, "pause excluded");
    paused.reset(timing, 1000);
    check(paused.roundNumber(1000) == 1 && paused.remaining(1000) == 600, "reset returns to round one");
    timing.idleMinutes = 30;
    auto idle = running(timing, 5);
    idle.activity(10);
    idle.advance(1810);
    check(idle.state() == State::paused && idle.takeAutoStopped(), "idle stops first");
    check(!idle.takeAutoStopped() && idle.reminder() == Reminder::none, "idle event consumed");
    auto slept = running(timing, 5);
    slept.advance(1250);
    check(slept.reminder() == Reminder::shortBreak, "catch up with one current reminder");
    check(slept.roundNumber(1250) == 3 && slept.remaining(1250) == 550, "delayed wake catches up by elapsed time");
    slept.startRest(1250);
    slept.advance(1300);
    check(slept.elapsed(1300) == 1285, "rest ends at its deadline even after a delayed wake");
}
