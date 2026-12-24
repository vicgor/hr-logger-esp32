#pragma once
#include <Arduino.h>
#include "xpt2046.h"

namespace xpt2046 {
struct Gpio {
  static constexpr int clk = 42, din = 2, dout = 41, cs = 1;

  static void deselect() {
    pinMode(cs, OUTPUT);
    digitalWrite(cs, HIGH);
  }

  void begin() {
    deselect();
    pinMode(clk, OUTPUT);
    digitalWrite(clk, LOW);
    pinMode(din, OUTPUT);
    digitalWrite(din, LOW);
    pinMode(dout, INPUT_PULLDOWN);
  }

  void select(bool active) {
    digitalWrite(cs, active ? LOW : HIGH);
    delayMicroseconds(1);
  }
  void data(bool high) { digitalWrite(din, high ? HIGH : LOW); }
  bool input() { return digitalRead(dout) == HIGH; }
  void clock(bool high) {
    digitalWrite(clk, high ? HIGH : LOW);
    delayMicroseconds(1);
  }
};
}  // namespace xpt2046
