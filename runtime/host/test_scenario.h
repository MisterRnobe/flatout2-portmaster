#pragma once
#include <cstdint>
namespace fo2test {
enum class ScenarioState { Waiting, Navigating, AwaitingRace, Ready, Failed, Cancelled };
struct ScenarioUpdate {
  int press = -1, release = -1; // 0: confirm, 1: right
  bool ready = false, failed = false, cancelled = false, capture = false;
};
class RaceScenario {
  bool enabled_;
  bool directRace_;
  bool sceneBootstrap_;
  ScenarioState state_ = ScenarioState::Waiting;
  double began_ = -1, firstFrame_ = -1, pressed_ = 0, next_ = 0, race_ = -1;
  uint32_t lastFrame_ = 0, raceFrame_ = 0;
  int held_ = -1;
  unsigned step_ = 0;
  unsigned maxSteps_;
  bool waitForFrame_;
  bool cancel_ = false;
public:
  explicit RaceScenario(bool enabled,bool directRace=false,bool sceneBootstrap=false,unsigned maxSteps=8, bool waitForFrame=false) : enabled_(enabled),directRace_(directRace),sceneBootstrap_(sceneBootstrap),maxSteps_(maxSteps),waitForFrame_(waitForFrame) {}
  unsigned steps()const{return sceneBootstrap_?1:directRace_?5:maxSteps_;}
  bool enabled() const { return enabled_; }
  ScenarioState state() const { return state_; }
  unsigned step() const { return step_; }
  void cancel() { cancel_ = true; }
  ScenarioUpdate tick(double seconds, uint32_t frame, bool racing, bool viewReady=true,bool raceLoaded=false) {
    ScenarioUpdate out;
    if (!enabled_ || state_ == ScenarioState::Ready || state_ == ScenarioState::Failed ||
        state_ == ScenarioState::Cancelled) return out;
    if (began_ < 0) began_ = seconds;
    auto release = [&] { out.release = held_; held_ = -1; };
    if (cancel_) {
      release();state_ = ScenarioState::Cancelled;out.cancelled = true;return out;
    }
    if (frame && firstFrame_ < 0) firstFrame_ = seconds;
    // Direct scene navigation cannot advance before the game presents.
    const double timeoutStart = sceneBootstrap_ ? firstFrame_ : began_;
    if (timeoutStart >= 0 && seconds - timeoutStart >= 180) {
      release();state_ = ScenarioState::Failed;out.failed = true;out.capture = true;return out;
    }
    if (racing) {
      release();state_ = ScenarioState::AwaitingRace;
      if (race_ < 0) { race_ = seconds;raceFrame_ = frame; }
      if (seconds - race_ >= .5 && uint32_t(frame - raceFrame_) >= 3 && viewReady) {
        state_ = ScenarioState::Ready;out.ready = true;out.capture = true;
      }
      return out;
    }
    // Once physics is observed, never send more menu keys during a transition.
    if (race_ >= 0) { race_ = seconds;raceFrame_ = frame;return out; }
    if (held_ >= 0) {
      // Do not lose a press during a slow menu frame on the iPad.
      if (seconds - pressed_ >= .2 && (!waitForFrame_ || frame != lastFrame_)) { release();out.capture = true; }
      return out;
    }
    if (firstFrame_ < 0 || frame < 60 || seconds - firstFrame_ < 1) return out;
    if(sceneBootstrap_&&!raceLoaded){state_=ScenarioState::AwaitingRace;return out;}
    if (step_ >= steps()) { state_ = ScenarioState::AwaitingRace;return out; }
    // The direct Lua path loads a race but leaves its Start Derby prompt.
    // Confirm once only after actual race physics, never while still loading
    // or in the Single Player frontend. Readiness still requires active play.
    if (directRace_ && !sceneBootstrap_ && step_ >= 4 && !raceLoaded) { state_ = ScenarioState::AwaitingRace;return out; }
    // A cold startup can consume the whole wall-clock delay while the
    // profile screen is still loading. Let its animation advance before
    // confirming the profile and then Single Player.
    const uint32_t minFrames = directRace_ && !sceneBootstrap_ && (step_ == 2 || step_ == 3) ? 120 : 5;
    if (seconds < next_ || (step_ && uint32_t(frame - lastFrame_) < minFrames)) return out;
    held_ = step_ == 6 ? 1 : 0;
    ++step_;pressed_ = seconds;next_ = seconds + 4;lastFrame_ = frame;
    state_ = ScenarioState::Navigating;out.press = held_;
    return out;
  }
};
inline const char *scenarioStateName(ScenarioState state) {
  switch (state) {
  case ScenarioState::Waiting: return "waiting";
  case ScenarioState::Navigating: return "navigating";
  case ScenarioState::AwaitingRace: return "awaiting-race";
  case ScenarioState::Ready: return "ready";
  case ScenarioState::Failed: return "failed";
  case ScenarioState::Cancelled: return "cancelled";
  }
  return "failed";
}
} // namespace fo2test
