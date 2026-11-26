#pragma once
#include "long_frame_actions.h"

namespace LongFrame {
class PressFilter {
 public:
  bool forward(const uint8_t token[8], bool firstInBurst, uint32_t nowUs) {
    const int action = actionIndex(token);
    if (action < 0) return firstInBurst; // Preserve unknown raw RX diagnostics.
    // A single adjustment tap on the tested remote can have two groups
    // separated by 76-97 ms while scanning. There is no decoded press counter.
    const bool fresh = action != lastAction || uint32_t(nowUs - lastValidUs) >= 150000;
    lastAction = action;
    lastValidUs = nowUs;
    return fresh;
  }

 private:
  int lastAction = -1;
  uint32_t lastValidUs = 0;
};
} // namespace LongFrame
