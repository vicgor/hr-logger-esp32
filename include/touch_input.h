#pragma once
#include <stdint.h>

namespace tft_input {
enum class Screen { Startup, Dashboard, Info };
enum class Button { None, Rest, Move, Walk, Adjust, Artifact, Info, Back };

struct Press {
  Button button;
  uint64_t contact_ms;
};

inline Button hit_test(Screen screen, bool marks_enabled, int x, int y) {
  if (x < 0 || x >= 320 || y < 0 || y >= 240) return Button::None;
  if (screen == Screen::Info) return y >= 197 ? Button::Back : Button::None;
  if (screen != Screen::Dashboard || y < 160) return Button::None;
  if (y >= 200 && x >= 213) return Button::Info;
  if (!marks_enabled) return Button::None;
  if (y >= 200) return x < 106 ? Button::Adjust : Button::Artifact;
  if (x < 106) return Button::Rest;
  return x < 213 ? Button::Move : Button::Walk;
}

class TouchInput {
 public:
  // Supply monotonic milliseconds and calibrated pixels, including release samples.
  Press poll(uint64_t now, Screen screen, bool marks_enabled, bool down, int x, int y) {
    const Press none{Button::None, 0};
    const bool changed = screen != screen_;
    screen_ = screen;
    if (!down) {
      state_ = State::Idle;
      return none;
    }
    if (changed) state_ = State::Blocked;
    if (state_ == State::Blocked) return none;

    const Button target = hit_test(screen, marks_enabled, x, y);
    if (target == Button::None || (state_ == State::Tracking && target != candidate_)) {
      state_ = State::Blocked;
      return none;
    }
    if (state_ == State::Idle) {
      if (accepted_ && now - last_accept_ < 250) {
        state_ = State::Blocked;
        return none;
      }
      candidate_ = target;
      start_ = now;
      state_ = State::Tracking;
    }
    if (now - start_ < 50) return none;
    state_ = State::Blocked;
    accepted_ = true;
    last_accept_ = now;
    return {candidate_, start_};
  }

 private:
  enum class State { Idle, Tracking, Blocked };
  State state_ = State::Idle;
  Screen screen_ = Screen::Dashboard;
  Button candidate_ = Button::None;
  bool accepted_ = false;
  uint64_t start_ = 0, last_accept_ = 0;
};
}  // namespace tft_input
