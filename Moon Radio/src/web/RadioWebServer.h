#pragma once

#include <Arduino.h>
#include <DNSServer.h>
#include <WebServer.h>

class RadioController;

class RadioWebServer {
 public:
  explicit RadioWebServer(RadioController& radio);

  void begin();
  void loop();

 private:
  void registerRoutes();
  void serveFile(const String& path, const String& contentType);
  void serveHome();
  void serveWifiForm();
  void sendStations();
  void sendPresets();
  void sendSdDirectory(bool includeAll = false);
  void sdMkdir();
  void sdDelete();
  void sdDownload();
  void sdCopyStart();
  void sdCopyStep();
  void sdCopyStatus();
  void sdUploadChunk();
  void sdUploadFinished();
  void sendStatus();
  void sendBuffer();
  void sendCurrentLogo();
  void sendBackgrounds();
  void deleteBackground();
  void fsPing();
  void fsInfo();
  void fsList();
  void fsRead();
  void fsUploadChunk();
  void fsUploadFinished();
  void fsDelete();
  void fsMkdir();
  void fsRmdir();
  void fsReboot();
  void streamFsDirectory(const String& directory, bool& first,
                         uint8_t depth, String& output);
  void addStation();
  void updateStation();
  void deleteStation();
  void moveStation();
  void selectPresetBank();
  void savePreset();
  void deletePreset();
  void playPreset();
  void backgroundUploadFinished();
  void backgroundUploadChunk();
  void logoUploadFinished();
  void logoUploadChunk();
  void artworkCacheFinished();
  void artworkCacheChunk();
  void artworkProxy();
  void notFound();

  String argument(const String& name) const;
  static String jsonEscape(const String& value);
  static String jsonStringField(const String& body, const String& name);
  static int jsonIntField(const String& body, const String& name,
                          int fallback);
  static String contentTypeFor(const String& path);
  static bool normalizeFsPath(String input, String& output,
                              bool allowRoot = false);
  static bool ensureParentDirectories(const String& path);
  static String safeLogoFilename(String filename);

  RadioController& radio_;
  DNSServer dns_;
  WebServer server_{80};
  File sdUploadFile_;
  String sdUploadPath_, sdUploadTemporary_, sdUploadError_;
  size_t sdUploadBytes_{0};
  int sdUploadStatus_{400};
  bool sdUploadStarted_{false}, sdUploadComplete_{false}, sdUploadOwnsLock_{false};
  File sdCopySource_, sdCopyTarget_;
  String sdCopyTemporary_, sdCopyDestination_, sdCopyError_;
  size_t sdCopyBytes_{0}, sdCopyTotal_{0};
  bool sdCopyBusy_{false}, sdCopyComplete_{false};
  uint8_t* sdCopyBuffer_{nullptr};
  static constexpr size_t kSdCopyBufferSize = 8192;
  File backgroundUploadFile_;
  File logoUploadFile_;
  File artworkUploadFile_;
  File fsUploadFile_;
  String fsUploadPath_, fsUploadTemporary_, fsUploadError_;
  size_t fsUploadBytes_{0};
  int fsUploadStatus_{400};
  bool fsUploadStarted_{false}, fsUploadComplete_{false};
  String backgroundUploadPath_;
  String backgroundUploadError_;
  String logoUploadPath_;
  String artworkUploadPath_;
  String artworkUploadUrl_;
  size_t backgroundUploadBytes_{0};
  size_t logoUploadBytes_{0};
  size_t artworkUploadBytes_{0};
  bool backgroundUploadFailed_{false};
  bool logoUploadFailed_{false};
  bool artworkUploadFailed_{false};
  bool backgroundUploadFinalizePending_{false};
  bool restartPending_{false};
  bool dnsRunning_{false};
  uint32_t restartAt_{0};
};
