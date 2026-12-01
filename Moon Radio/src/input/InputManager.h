#pragma once

#include <Arduino.h>
#include "options.h"

class Rotary;

struct InputActions {
  void* context{nullptr};
  void (*stationPrevious)(void*){nullptr};
  void (*stationNext)(void*){nullptr};
  void (*primaryEncoderLeft)(void*){nullptr};
  void (*primaryEncoderRight)(void*){nullptr};
  void (*togglePlayback)(void*){nullptr};
  void (*stationLongPress)(void*){nullptr};
  void (*volumeDown)(void*){nullptr};
  void (*volumeUp)(void*){nullptr};
  void (*activity)(void*){nullptr};
};

class InputManager {
 public:
  void begin(const InputActions& actions);
  void loop();

 private:
  struct Encoder {
    uint8_t pinA;
    uint8_t pinB;
    uint8_t pinButton;
    bool rawButton{true};
    bool stableButton{true};
    bool longPressFired{false};
    uint32_t buttonChangedAt{0};
    volatile int16_t interruptAccumulator{0};
    bool interruptDriven{false};
    Rotary* rotary{nullptr};
  };

  static void IRAM_ATTR encoderInterrupt(void* argument);

  void updateEncoder(Encoder& encoder, void (*left)(void*),
                     void (*right)(void*), void (*pressed)(void*),
                     void (*longPressed)(void*) = nullptr);

  InputActions actions_;
  Encoder stationEncoder_{0, 0, 0};
  Encoder volumeEncoder_{0, 0, 0};
};
