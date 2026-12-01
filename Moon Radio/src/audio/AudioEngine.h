#pragma once

#include <Audio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <vector>

#include "AudioSnapshot.h"
#include "AudioSpectrum.h"

class AudioEngine {
 public:
  enum class ArtworkEventKind : uint8_t { IcyLogo, EmbeddedImage };

  struct ArtworkEvent {
    ArtworkEventKind kind{ArtworkEventKind::IcyLogo};
    char text[384]{};
    uint8_t segmentValues{0};
    uint32_t segments[16]{};
  };

  AudioEngine();
  ~AudioEngine();

  bool begin(uint8_t volume);
  void loop();

  bool connect(const String& url);
  bool connectFile(fs::FS& fs, const String& path, int32_t seconds = -1);
  bool speak(const String& text, const String& lang);
  void stop();
  // End temporary speech without treating the prior silent state as a stream
  // failure. Play reconnects the selected source when explicitly requested.
  void stopAndKeepPaused();
  bool togglePause();
  void setVolume(uint8_t volume);
  void setConnectionError(const char* message);

  AudioLevels levels();
  void setVisualizationEnabled(bool enabled);
  AudioSnapshot snapshot(const String& stationName);
  bool consumeEndOfFile();
  // A dekóder által jelzett lassú adatfolyamot a vezérlő a nem létfontosságú
  // hálózati háttérmunkák (például borítókeresés) átmeneti szüneteltetésére
  // használhatja. A lejátszás működésébe nem avatkozik be.
  bool consumeSlowStreamWarning();
  bool takeArtworkEvent(ArtworkEvent& event);
  // Mióta szól stabilan az aktuális stream ("stream ready" óta, ms; 0, ha
  // még nem kész vagy a könyvtár újrakapcsolódik), illetve mióta indult az
  // utolsó kapcsolódás.  A belső RAM-ot igénylő háttérmunkák (logó, borító,
  // metaadat, időjárás) ezek alapján várják meg a TLS-kézfogás végét.
  uint32_t streamReadyForMs() const;
  uint32_t msSinceConnect() const;

  size_t bufferFilled();
  size_t bufferFree();
  size_t bufferSize();
  bool running();
  bool paused() const;
  uint32_t audioCurrentTime();
  uint32_t audioStackFreeWords();

 private:
  struct DeferredLog {
    uint8_t event{static_cast<uint8_t>(Audio::evt_log)};
    char text[256]{};
  };

  static void audioInfoCallback(Audio::msg_t message);
  static void streamTaskEntry(void* context);
  void streamTask();
  bool lockAudio(TickType_t timeout = portMAX_DELAY);
  void unlockAudio();
  void processDeferredLogs();
  void deferAudioLog(Audio::event_t event, const char* text);
  void handleAudioInfo(Audio::msg_t message);
  void setOutputEnabled(bool enabled);
  static uint8_t toInternalVolume(uint8_t displayVolume);

  static AudioEngine* instance_;

  Audio audio_;
  AudioSpectrum spectrum_;
  QueueHandle_t artworkQueue_{nullptr};
  QueueHandle_t logQueue_{nullptr};
  mutable SemaphoreHandle_t metadataMutex_{nullptr};
  // Az Audio objektum állapotát módosító hívások (loop, connecttohost,
  // setDefaults, pauseResume) kizárása a stream-olvasó task és a fő loop
  // között.
  SemaphoreHandle_t audioMutex_{nullptr};
  TaskHandle_t streamTask_{nullptr};
  TaskHandle_t mainTask_{nullptr};
  String streamTitle_;
  String artist_;
  String title_;
  String codec_;
  String statusText_;
  String stateCode_{"BOOT"};
  uint32_t bitrateKbps_{0};
  uint8_t volume_{8};
  volatile bool paused_{false};
  volatile bool connecting_{false};
  volatile bool endOfFile_{false};
  volatile bool slowStreamWarning_{false};
  volatile bool suppressEndOfFile_{false};
  volatile bool initialized_{false};
  volatile bool commandQueued_{false};
  volatile bool connectAttempted_{false};
  volatile bool tcpConnected_{false};
  // Diagnosztika a stream taskból (a fő loop olvassa ki 5 mp-enként).
  volatile uint32_t diagLoops_{0};
  volatile uint32_t diagAvailMax_{0};
  volatile uint32_t diagAvailSum_{0};
  volatile uint32_t diagAvailSamples_{0};
  // Helyi fájl (TTS) lejátszásakor a flash-olvasás nem futhat a PSRAM-stackű
  // stream-taskban, ezért ilyenkor a fő loop hívja az Audio::loop()-ot.
  volatile bool localFilePlayback_{false};
  bool outputEnabled_{false};
  String currentUrl_;
  uint32_t connectStartedAt_{0};
  volatile uint32_t streamReadyAt_{0};
};
