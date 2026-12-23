#pragma once
#include "evidence.h"

namespace hug {
// Single writer (desktop event loop). A ticket is invalid after stop or a new round.
class Task {
public:
    enum Phase { Idle, Planning, Running, Selecting, Consent, Thinking, Approval, Verifying, Reviewing, Paused };
    Phase phase() const { return state; }
    quint64 ticket() const { return generation; }
    int round() const { return rounds; }
    bool review(quint64 id, Evidence result, bool continuous) {
        if (id != generation || state != Verifying) return false;
        state = Reviewing;
        return continuous && result != Evidence::Unknown;
    }
    void plan() { stop(); repairs = 0; state = Planning; }
    int repairCount() const { return repairs; }
    // Includes alternating error types. Only committed input resets this budget.
    bool recoveryExhausted() const { return repairs>=12; }
    // Re-read the UI after a rejected action. Slow down repeated failures
    // without treating the number of failures as permission to stop or click.
    int recoveryDelayMs() const {
        static constexpr int delays[]={350,350,600,900,1400,2000};
        return delays[qBound(0,repairs-1,int(std::size(delays))-1)];
    }
    void inputSubmitted(quint64 id) {
        if (generation==id && state==Verifying) repairs=0;
    }
    // Invalidate every outstanding callback and discard the previous grant before a new decision.
    bool repair(quint64 id, bool automaticRecovery = false) {
        if (id != generation || (!automaticRecovery && repairs >= 2) || (state != Planning && state != Thinking && state != Approval && state != Verifying && state != Reviewing && state != Running)) return false;
        ++repairs;
        ++generation;
        pending.reset();
        state = (state == Planning || state == Running) ? Planning : Reviewing;
        return true;
    }
    // Invalidate the old approval, batch and callbacks. Resuming can only
    // start a new observation, never consume the previously proposed step.
    void pauseDisplay() {
        ++generation;
        pending.reset();
        state = Paused;
    }
    bool resumeDisplay() {
        if (state != Paused) return false;
        repairs = 0;
        state = Reviewing;
        return true;
    }
    bool redirect(quint64 id) {
        if (!thinking(id)) return false;
        ++generation;
        state = Selecting;
        return true;
    }
    bool beginRun(quint64 id) {
        if (state != Planning || generation != id) return false;
        state = Running;
        return true;
    }
    bool running(quint64 id) const { return state == Running && generation == id; }
    void start() { stop(); state = Selecting; repairs = rounds = 0; }
    void stop() { ++generation; state = Idle; pending.reset(); }
    void selected() { if (state == Selecting) state = Consent; }
    bool observe() {
        if (state != Consent && state != Reviewing) return false;
        ++rounds;
        ++generation;
        state = Thinking;
        return true;
    }
    // A changed display or foreground can invalidate an observation while a
    // response is being processed or an approved action is being checked.
    // Start a fresh observation and invalidate callbacks from the old frame.
    bool reobserve(quint64 id) {
        if (id != generation || (state != Thinking && state != Verifying)) return false;
        ++rounds;
        ++generation;
        pending.reset();
        state = Thinking;
        return true;
    }
    // Each step needs a fresh approval ticket, but only a new observation consumes a model round.
    bool nextStep() {
        if (state!=Reviewing) return false;
        ++generation;
        state=Thinking;
        return true;
    }
    bool thinking(quint64 id) const { return state == Thinking && generation == id; }
    bool propose(quint64 id, const Action &action) {
        if (!thinking(id) || action.kind == Kind::Done || action.kind == Kind::Node || action.kind == Kind::Find || action.kind == Kind::Switch) return false;
        pending = action;
        state = Approval;
        return true;
    }
    std::optional<Action> consume(quint64 id) {
        if (state!=Approval || generation!=id || !pending) return {};
        auto action=std::move(pending);
        pending.reset();
        state=Verifying;
        return action;
    }
    template<class Driver> bool approve(quint64 id, Driver &driver) {
        auto action=consume(id);
        if (!action) return false;
        if (!driver.current() || !driver.submit(*action)) { stop(); return false; }
        return true;
    }
private:
    Phase state = Idle;
    quint64 generation = 0;
    int rounds = 0, repairs = 0;
    std::optional<Action> pending;
};
}
