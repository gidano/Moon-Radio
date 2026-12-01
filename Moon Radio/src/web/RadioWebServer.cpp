#include "../i18n/Language.h"
#include "RadioWebServer.h"

#include <HTTPClient.h>
#include <LittleFS.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <esp_heap_caps.h>
#include <cstring>
#include <memory>
#include <new>
#include <vector>

#include "../app/RadioController.h"
#include "../artwork/MemoryArtwork.h"

namespace {

constexpr const char* kJson = "application/json; charset=utf-8";

String normalizeLogo(String logo) {
  logo.trim();
  if (logo.isEmpty()) logo = "nologo";
  return logo;
}

bool collectRemoveTargets(const String& path, std::vector<String>& files,
                          std::vector<String>& dirs) {
  File entry = LittleFS.open(path, FILE_READ);
  if (!entry) return false;

  if (!entry.isDirectory()) {
    entry.close();
    files.push_back(path);
    return true;
  }

  File child = entry.openNextFile();
  while (child) {
    String childPath = child.path();
    if (childPath.isEmpty()) childPath = child.name();
    childPath.replace("\\", "/");
    if (!childPath.startsWith("/")) {
      childPath = path == "/" ? "/" + childPath : path + "/" + childPath;
    }
    while (childPath.indexOf("//") >= 0) childPath.replace("//", "/");
    const bool childIsDir = child.isDirectory();
    child.close();

    if (childIsDir) {
      if (!collectRemoveTargets(childPath, files, dirs)) return false;
    } else {
      files.push_back(childPath);
    }

    child = entry.openNextFile();
  }

  entry.close();
  dirs.push_back(path);
  return true;
}

bool removeRecursive(const String& path) {
  if (path == "/") return false;
  std::vector<String> files;
  std::vector<String> dirs;
  if (!collectRemoveTargets(path, files, dirs)) return false;

  bool ok = true;
  for (const String& filePath : files) {
    if (LittleFS.exists(filePath) && !LittleFS.remove(filePath)) ok = false;
    delay(0);
  }
  // collectRemoveTargets appends directories after their descendants.
  // Remove them in that order: a parent cannot be removed while still nonempty.
  for (const String& dirPath : dirs) {
    if (dirPath != "/" && LittleFS.exists(dirPath) && !LittleFS.rmdir(dirPath)) {
      ok = false;
    }
    delay(0);
  }
  return ok;
}

// All SD management paths stay within the card and may not address our
// temporary transfer files. FAT has no symlinks; normalize rejects dot paths.
bool sdManagedPath(const String& requested, String& path, bool allowRoot = false) {
  if (!SdLibrary::normalize(requested, path) || (!allowRoot && path == "/")) return false;
  for (unsigned start = 1; start < path.length();) {
    int end = path.indexOf('/', start);
    if (end < 0) end = path.length();
    const String part = path.substring(start, end);
    if (part.startsWith(".moon-sd-") || part.length() > 255 ||
        part.endsWith(".") || part.endsWith(" ") || part.indexOf(':') >= 0 || part.indexOf('*') >= 0 || part.indexOf('?') >= 0 ||
        part.indexOf('"') >= 0 || part.indexOf('<') >= 0 || part.indexOf('>') >= 0 ||
        part.indexOf('|') >= 0) return false;
    start = end + 1;
  }
  return true;
}

String sdParent(const String& path) {
  const int slash = path.lastIndexOf('/');
  return slash <= 0 ? String("/") : path.substring(0, slash);
}

bool sdDirectoryExists(fs::FS& fs, const String& path) {
  File dir = fs.open(path, FILE_READ);
  const bool ok = dir && dir.isDirectory();
  if (dir) dir.close();
  return ok;
}

bool collectSdRemoveTargets(fs::FS& fs, const String& path, unsigned,
                            size_t& pathBytes, std::vector<String>& files,
                            std::vector<String>& dirs) {
  std::vector<String> pending;
  pathBytes = path.length();
  pending.push_back(path);
  while (!pending.empty()) {
    const String current = pending.back();
    pending.pop_back();
    if (files.size() + dirs.size() + pending.size() >= 4096) return false;
    unsigned depth = 0;
    for (unsigned i = 0; i < current.length(); ++i) if (current[i] == '/') ++depth;
    if (depth > 16) return false;
    File entry = fs.open(current, FILE_READ);
    if (!entry) return false;
    if (!entry.isDirectory()) { entry.close(); files.push_back(current); continue; }
    dirs.push_back(current);
    while (File child = entry.openNextFile()) {
      String name = child.name();
      name = name.substring(name.lastIndexOf('/') + 1);
      child.close();
      if (name.isEmpty() || name == "." || name == ".." || name.startsWith(".moon-sd-")) {
        entry.close(); return false;
      }
      if (files.size() + dirs.size() + pending.size() >= 4096) { entry.close(); return false; }
      const String childPath = current + "/" + name;
      pathBytes += childPath.length();
      if (pathBytes > 256 * 1024) { entry.close(); return false; }
      pending.push_back(childPath);
      delay(0);
    }
    entry.close();
  }
  // Parents were collected before descendants; remove the descendants first.
  for (size_t left = 0, right = dirs.size(); left < right && left < --right; ++left) {
    String tmp = dirs[left]; dirs[left] = dirs[right]; dirs[right] = tmp;
  }
  return true;
}

size_t littleFsFreeBytes() {
  const size_t total = LittleFS.totalBytes();
  const size_t used = LittleFS.usedBytes();
  return total > used ? total - used : 0;
}

void purgeCacheForSpace(size_t requiredBytes) {
  if (!LittleFS.exists("/cache")) LittleFS.mkdir("/cache");
  if (littleFsFreeBytes() >= requiredBytes) return;

  File root = LittleFS.open("/cache");
  if (!root || !root.isDirectory()) return;
  for (File file = root.openNextFile(); file && littleFsFreeBytes() < requiredBytes;
       file = root.openNextFile()) {
    String path = file.path();
    const size_t size = file.size();
    file.close();
    if (!path.startsWith("/cache/")) continue;
    if (LittleFS.remove(path)) {
      Serial.printf("[web] cache helyfelszabaditas: %s (%u byte)\n",
                    path.c_str(), static_cast<unsigned>(size));
    }
    delay(0);
  }
  root.close();
}

const char* visualizerModeName(uint8_t mode) {
  switch (mode) {
    case 1:
      return "vu";
    case 2:
      return "off";
    default:
      return "spectrum";
  }
}

}  // namespace

RadioWebServer::RadioWebServer(RadioController& radio) : radio_(radio) {}

void RadioWebServer::begin() {
  registerRoutes();
  if (radio_.wifi().accessPointMode()) {
    dnsRunning_ = dns_.start(53, "*", WiFi.softAPIP());
  }
  server_.begin();
  Serial.printf("[web] http://%s/\n", radio_.wifi().address().c_str());
}

void RadioWebServer::loop() {
  if (dnsRunning_) dns_.processNextRequest();
  server_.handleClient();
  sdCopyStep();
  if (backgroundUploadFinalizePending_) {
    backgroundUploadFinalizePending_ = false;
    radio_.endBackgroundUploadMode();
  }
  if (restartPending_ && static_cast<int32_t>(millis() - restartAt_) >= 0) {
    ESP.restart();
  }
}

void RadioWebServer::registerRoutes() {
  server_.on("/", HTTP_GET, [this]() { serveHome(); });
  server_.on("/dlna", HTTP_GET, [this]() {
    serveFile("/web/dlna.html", "text/html; charset=utf-8");
  });
  server_.on("/api/dlna", HTTP_GET, [this]() {
    if (radio_.fsMaintenance()) { server_.send(409, kJson, "{\"error\":\"Maintenance\"}"); return; }
    SoapString json = radio_.dlna().json();
    // Send directly from PSRAM, without a full-size Arduino String copy.
    if (!json.endsWith("}")) { server_.send(503, kJson, "{\"error\":\"memory\"}"); return; }
    server_.sendHeader("Cache-Control", "no-store");
    server_.setContentLength(json.length()); server_.send(200, kJson, "");
    server_.sendContent(json.c_str(), json.length());
  });
  server_.on("/api/dlna/scan", HTTP_POST, [this]() {
    const bool ok = radio_.setDlnaMode() && radio_.dlna().scan();
    server_.send(ok ? 202 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/dlna/connect", HTTP_POST, [this]() {
    const String ip = argument("ip"), portText = argument("port");
    IPAddress address;
    bool valid = ip.length() <= 15 && address.fromString(ip) && ip == address.toString() &&
                 address[0] > 0 && address[0] < 224 && portText.length() > 0 && portText.length() <= 5;
    for (char c : portText) if (c < '0' || c > '9') valid = false;
    const long port = portText.toInt();
    if (!valid || port < 1 || port > 65535) {
      server_.send(400, kJson, "{\"ok\":false,\"error\":\"address\"}"); return;
    }
    const bool ok = radio_.setDlnaMode() && radio_.dlna().connect(ip, static_cast<uint16_t>(port));
    server_.send(ok ? 202 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/dlna/servers", HTTP_POST, [this]() {
    const bool ok = !radio_.fsMaintenance() && radio_.dlnaMode() && radio_.dlna().showServers();
    server_.send(ok ? 200 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/dlna/browse", HTTP_POST, [this]() {
    const String srv = argument("server"), offset = argument("offset"), revision = argument("revision");
    auto digits = [](const String& s) { if (s.isEmpty() || s.length() > 9) return false; for (char c : s) if (c < '0' || c > '9') return false; return true; };
    const bool ok = digits(srv) && digits(offset) && digits(revision) &&
      !radio_.fsMaintenance() && radio_.dlnaMode() &&
      radio_.dlna().browse(srv.toInt(), argument("id"), argument("title"), offset.toInt(), revision.toInt());
    server_.send(ok ? 202 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/dlna/play", HTTP_POST, [this]() {
    const String index = argument("index"), revision = argument("revision");
    auto digits = [](const String& s) { if (s.isEmpty() || s.length() > 9) return false; for (char c : s) if (c < '0' || c > '9') return false; return true; };
    const bool ok = digits(index) && digits(revision) && radio_.playDlna(index.toInt(), revision.toInt());
    server_.send(ok ? 200 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/search", HTTP_GET,
             [this]() { serveFile(String("/web/search_") + radio_.uiLanguage() + ".html", "text/html; charset=utf-8"); });
  server_.on("/stations", HTTP_GET,
             [this]() { serveFile("/web/stations.html", "text/html; charset=utf-8"); });
  server_.on("/settings", HTTP_GET,
             [this]() { serveFile(String("/web/settings_") + radio_.uiLanguage() + ".html", "text/html; charset=utf-8"); });
  server_.on("/style.css", HTTP_GET,
             [this]() { serveFile("/web/style.css", "text/css"); });
  server_.on("/theme.css", HTTP_GET,
             [this]() { serveFile("/web/theme.css", "text/css"); });
  server_.on("/favicon.ico", HTTP_GET,
             [this]() { serveFile("/web/favicon.svg", "image/svg+xml"); });
  server_.on("/wifi", HTTP_GET, [this]() { serveWifiForm(); });
  server_.on("/api/wifi", HTTP_POST, [this]() {
    const String ssid = argument("ssid");
    const String password = argument("password");
    if (!radio_.wifi().saveCredentials(ssid, password)) {
      server_.send(400, "text/plain; charset=utf-8",
                   Language::text("A Wi-Fi beállítás nem menthető."));
      return;
    }
    server_.send(200, "text/plain; charset=utf-8",
                 Language::text("Wi-Fi elmentve. Az eszköz újraindul."));
    restartPending_ = true;
    restartAt_ = millis() + 800;
  });

  server_.on("/api/wifi/networks", HTTP_GET, [this]() {
    if (radio_.fsMaintenance()) {
      server_.send(409, kJson, "{\"ok\":false}"); return;
    }
    std::vector<WifiManager::Network> networks;
    if (!radio_.wifi().savedNetworks(networks)) {
      server_.send(500, kJson, "{\"ok\":false}"); return;
    }
    String json = "{\"ok\":true,\"overflow\":" +
        String(networks.size() > WifiManager::kMaxNetworks ? "true" : "false") + ",\"networks\":[";
    for (size_t i = 0; i < networks.size() && i < WifiManager::kMaxNetworks; ++i) {
      if (i) json += ',';
      json += "{\"ssid\":\"" + jsonEscape(networks[i].ssid) + "\",\"hasPassword\":" +
          String(networks[i].password.isEmpty() ? "false" : "true") + "}";
    }
    json += "]}";
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, kJson, json);
  });
  server_.on("/api/wifi/networks", HTTP_POST, [this]() {
    if (radio_.fsMaintenance()) {
      server_.send(409, kJson, "{\"ok\":false}"); return;
    }
    std::array<WifiManager::NetworkEdit, WifiManager::kMaxNetworks> edits{};
    for (size_t i = 0; i < edits.size(); ++i) {
      const String suffix = String(static_cast<unsigned>(i));
      const String keep = argument("keep" + suffix);
      if (!server_.hasArg("ssid" + suffix) || !server_.hasArg("password" + suffix) ||
          !server_.hasArg("original" + suffix) || (keep != "0" && keep != "1")) {
        server_.send(400, kJson, "{\"ok\":false}"); return;
      }
      edits[i].ssid = argument("ssid" + suffix);
      edits[i].password = argument("password" + suffix);
      edits[i].originalSsid = argument("original" + suffix);
      edits[i].keepPassword = keep == "1";
    }
    if (!radio_.wifi().saveNetworks(edits)) {
      server_.send(400, kJson, "{\"ok\":false}"); return;
    }
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, kJson, "{\"ok\":true}");
  });

  server_.on("/api/stations", HTTP_GET, [this]() { sendStations(); });
  server_.on("/api/presets", HTTP_GET, [this]() { sendPresets(); });
  server_.on("/api/sd/list", HTTP_GET, [this]() { sendSdDirectory(); });
  server_.on("/api/sd/files", HTTP_GET, [this]() { sendSdDirectory(true); });
  server_.on("/api/sd/manage/stop", HTTP_POST, [this]() {
    const bool ok = radio_.stopSdForManagement();
    server_.send(ok ? 200 : 409, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"busy\"}");
  });
  server_.on("/api/sd/mkdir", HTTP_POST, [this]() { sdMkdir(); });
  server_.on("/api/sd/delete", HTTP_POST, [this]() { sdDelete(); });
  server_.on("/api/sd/download", HTTP_GET, [this]() { sdDownload(); });
  server_.on("/api/sd/copy", HTTP_POST, [this]() { sdCopyStart(); });
  server_.on("/api/sd/copy/status", HTTP_GET, [this]() { sdCopyStatus(); });
  server_.on("/api/sd/upload", HTTP_POST, [this]() { sdUploadFinished(); },
             [this]() { sdUploadChunk(); });

  server_.on("/api/sd/play", HTTP_POST, [this]() {
    const bool ok = radio_.playSdFile(argument("path"));
    server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/source", HTTP_POST, [this]() {
    const String source = argument("source");
    const bool ok = source == "dlna" ? radio_.setDlnaMode() :
        (source == "sd" || source == "radio") && radio_.setSdMode(source == "sd");
    server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/status", HTTP_GET, [this]() { sendStatus(); });
  server_.on("/api/frame", HTTP_GET, [this]() {
    constexpr size_t kRowBytes = static_cast<size_t>(DisplayManager::kWidth) * 2;
    uint8_t row[kRowBytes];
    if (!radio_.copyDisplayFrameRow(0, row, sizeof(row))) {
      server_.send(503, "text/plain; charset=utf-8", "Frame not ready");
      return;
    }
    const size_t total = kRowBytes * DisplayManager::kHeight;
    server_.setContentLength(total);
    server_.sendHeader("Cache-Control", "no-store");
    server_.sendHeader("X-W", String(DisplayManager::kWidth));
    server_.sendHeader("X-H", String(DisplayManager::kHeight));
    server_.send(200, "application/octet-stream", "");
    for (uint16_t y = 0; y < DisplayManager::kHeight; ++y) {
      if (!radio_.copyDisplayFrameRow(y, row, sizeof(row))) return;
      server_.sendContent(reinterpret_cast<const char*>(row), kRowBytes);
    }
  });
  server_.on("/api/language", HTTP_GET, [this]() {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, kJson, String("{\"language\":\"") + radio_.uiLanguage() + "\"}");
  });
  server_.on("/api/language", HTTP_POST, [this]() {
    String language = argument("language");
    if (language.isEmpty() && server_.hasArg("plain"))
      language = jsonStringField(server_.arg("plain"), "language");
    const bool ok = radio_.setUiLanguage(language);
    server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/buffer", HTTP_GET, [this]() { sendBuffer(); });
  server_.on("/api/logo/current.bmp", HTTP_GET,
             [this]() { sendCurrentLogo(); });
  server_.on("/api/backgrounds", HTTP_GET, [this]() { sendBackgrounds(); });
  server_.on("/api/background/delete", HTTP_POST,
             [this]() { deleteBackground(); });
  server_.on("/api/fs/ping", HTTP_GET, [this]() { fsPing(); });
  server_.on("/api/fs/info", HTTP_GET, [this]() { fsInfo(); });
  server_.on("/api/fs/list", HTTP_GET, [this]() { fsList(); });
  server_.on("/api/fs/read", HTTP_GET, [this]() { fsRead(); });
  server_.on("/upload", HTTP_POST, [this]() { fsUploadFinished(); }, [this]() { fsUploadChunk(); });
  server_.on("/api/fs/upload", HTTP_POST, [this]() { fsUploadFinished(); }, [this]() { fsUploadChunk(); });
  server_.on("/api/fs/delete", HTTP_POST, [this]() { fsDelete(); });
  server_.on("/api/fs/mkdir", HTTP_POST, [this]() { fsMkdir(); });
  server_.on("/api/fs/rmdir", HTTP_POST, [this]() { fsRmdir(); });
  server_.on("/api/reboot", HTTP_POST, [this]() { fsReboot(); });
  server_.on("/api/stations/add", HTTP_POST, [this]() { addStation(); });
  server_.on("/api/stations/update", HTTP_POST,
             [this]() { updateStation(); });
  server_.on("/api/stations/delete", HTTP_POST,
             [this]() { deleteStation(); });
  server_.on("/api/stations/reorder", HTTP_POST,
             [this]() { moveStation(); });
  server_.on("/api/stations/move", HTTP_POST,
             [this]() { moveStation(); });

  server_.on("/api/presets/bank", HTTP_POST,
             [this]() { selectPresetBank(); });
  server_.on("/api/presets/save", HTTP_POST,
             [this]() { savePreset(); });
  server_.on("/api/presets/delete", HTTP_POST,
             [this]() { deletePreset(); });
  server_.on("/api/presets/play", HTTP_POST,
             [this]() { playPreset(); });

  server_.on("/api/station", HTTP_POST, [this]() {
    const int index = argument("index").toInt();
    server_.send(radio_.selectStation(index) ? 200 : 400, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/volume", HTTP_POST, [this]() {
    radio_.setVolume(argument("volume").toInt());
    server_.send(200, kJson, "{\"ok\":true}");
  });
  server_.on("/api/screensaver", HTTP_GET, [this]() {
    const auto c = radio_.saverConfig();
    server_.send(200, kJson, "{\"active\":" + String(c.active ? "true" : "false") +
      ",\"visible\":" + String(radio_.saverVisible() ? "true" : "false") +
      ",\"color\":" + String(c.color) +
      ",\"playingEnabled\":" + String(c.playingEnabled ? "true" : "false") +
      ",\"playingBlank\":" + String(c.playingBlank ? "true" : "false") +
      ",\"playingDelay\":" + String(c.playingDelaySeconds) +
      ",\"stoppedEnabled\":" + String(c.stoppedEnabled ? "true" : "false") +
      ",\"stoppedBlank\":" + String(c.stoppedBlank ? "true" : "false") +
      ",\"stoppedDelay\":" + String(c.stoppedDelaySeconds) +
      ",\"dimEnabled\":" + String(c.dimEnabled ? "true" : "false") +
      ",\"delay\":" + String(c.dimDelaySeconds) + ",\"percent\":" + String(c.dimPercent) + "}");
  });
  server_.on("/api/screensaver", HTTP_POST, [this]() {
    const String active = argument("active"), color = argument("color"), dim = argument("dimEnabled");
    const String playing = argument("playingEnabled"), playingBlank = argument("playingBlank");
    const String stopped = argument("stoppedEnabled"), stoppedBlank = argument("stoppedBlank");
    const String delay = argument("delay"), percent = argument("percent");
    const String playingDelay = argument("playingDelay"), stoppedDelay = argument("stoppedDelay");
    auto booleanValue = [](const String& value) { return value == "0" || value == "1"; };
    auto decimal = [](const String& value) {
      if (value.isEmpty() || value.length() > 4) return false;
      for (size_t i = 0; i < value.length(); ++i) if (!isdigit(static_cast<unsigned char>(value[i]))) return false;
      return true;
    };
    if (!booleanValue(active) || !booleanValue(dim) || !booleanValue(playing) ||
        !booleanValue(playingBlank) || !booleanValue(stopped) || !booleanValue(stoppedBlank) ||
        color.length() != 6 || !decimal(delay) || !decimal(percent) ||
        !decimal(playingDelay) || !decimal(stoppedDelay)) {
      server_.send(400, kJson, "{\"ok\":false}"); return;
    }
    for (size_t i = 0; i < color.length(); ++i) {
      if (!isxdigit(static_cast<unsigned char>(color[i]))) { server_.send(400, kJson, "{\"ok\":false}"); return; }
    }
    const long seconds = delay.toInt(), level = percent.toInt();
    const long playingSeconds = playingDelay.toInt(), stoppedSeconds = stoppedDelay.toInt();
    if (seconds < 1 || seconds > 3600 || level < 1 || level > 100 ||
        playingSeconds < 1 || playingSeconds > 3600 || stoppedSeconds < 1 || stoppedSeconds > 3600) {
      server_.send(400, kJson, "{\"ok\":false}"); return;
    }
    DisplayManager::SaverConfig c;
    c.active = active == "1"; c.color = strtoul(color.c_str(), nullptr, 16);
    c.playingEnabled = playing == "1"; c.playingBlank = playingBlank == "1"; c.playingDelaySeconds = playingSeconds;
    c.stoppedEnabled = stopped == "1"; c.stoppedBlank = stoppedBlank == "1"; c.stoppedDelaySeconds = stoppedSeconds;
    c.dimEnabled = dim == "1"; c.dimDelaySeconds = seconds; c.dimPercent = level;
    radio_.setSaverConfig(c);
    server_.send(200, kJson, "{\"ok\":true}");
  });
  server_.on("/api/brightness", HTTP_GET, [this]() {
    server_.send(200, kJson,
                 "{\"value\":" + String(radio_.brightness()) + "}");
  });
  server_.on("/api/brightness", HTTP_POST, [this]() {
    radio_.setBrightness(argument("val").toInt());
    server_.send(200, kJson, "{\"ok\":true}");
  });
  server_.on("/api/settings", HTTP_GET, [this]() {
    const WeatherConfig weather = radio_.weatherConfig();
    const RadioController::ClockTtsConfig clockTts = radio_.clockTtsConfig();
    const String backgroundPath = radio_.backgroundPath();
    server_.send(200, kJson,
                 "{\"uiLanguage\":\"" + String(radio_.uiLanguage()) + "\",\"timezone\":\"" +
                     jsonEscape(radio_.timezone()) +
                     "\",\"background\":{\"enabled\":" +
                     String(radio_.backgroundEnabled() ? "true" : "false") +
                     ",\"path\":\"" + jsonEscape(backgroundPath) +
                     "\",\"opacity\":" + String(radio_.backgroundOpacity()) +
                     ",\"invertColors\":" +
                     String(radio_.colorInverted() ? "true" : "false") +
                     ",\"flipScreen\":" +
                     String(radio_.screenFlipped() ? "true" : "false") +
                     "},\"visualizer\":{\"mode\":\"" +
                     visualizerModeName(radio_.visualizerMode()) +
                     "\"},\"display\":{\"headerIp\":" +
                     String(radio_.headerIpVisible() ? "true" : "false") +
                     ",\"wifiDetails\":" +
                     String(radio_.wifiDetailsVisible() ? "true" : "false") +
                     ",\"volumeGraphic\":" +
                     String(radio_.volumeGraphicVisible() ? "true" : "false") +
                     ",\"bufferBar\":" +
                     String(radio_.bufferBarVisible() ? "true" : "false") +
                     ",\"diagnostics\":" +
                     String(radio_.diagnosticsVisible() ? "true" : "false") +
                     ",\"albumCovers\":" +
                     String(radio_.albumCoversEnabled() ? "true" : "false") +
                     ",\"lastFmApiKey\":\"" +
                     jsonEscape(radio_.lastFmApiKey()) + "\"" +
                     "},\"weather\":{\"enabled\":" +
                     String(weather.enabled ? "true" : "false") +
                     ",\"latitude\":" + String(weather.latitude, 4) +
                     ",\"longitude\":" + String(weather.longitude, 4) +
                     ",\"intervalMinutes\":" +
                     String(weather.intervalMinutes) +
                     ",\"mode\":\"" +
                     String(weather.mode == WeatherDisplayMode::Today
                                ? "today"
                                : weather.mode == WeatherDisplayMode::Tomorrow
                                      ? "tomorrow"
                                      : "current") +
                     "\"},\"clockTts\":{\"enabled\":" +
                     String(clockTts.enabled ? "true" : "false") +
                     ",\"language\":\"" + jsonEscape(clockTts.language) +
                     "\",\"intervalMinutes\":" +
                     String(clockTts.intervalMinutes) +
                     ",\"onlyWhenNoStream\":" +
                     String(clockTts.onlyWhenNoStream ? "true" : "false") +
                     ",\"quietHoursEnabled\":" +
                     String(clockTts.quietHoursEnabled ? "true" : "false") +
                     ",\"quietFromMinutes\":" +
                     String(clockTts.quietFromMinutes) +
                     ",\"quietToMinutes\":" +
                     String(clockTts.quietToMinutes) + "}}");
  });
  server_.on("/api/settings", HTTP_POST, [this]() {
    const String body = server_.hasArg("plain") ? server_.arg("plain") : "";
    String requestedAlbumCovers = argument("albumCovers");
    if (requestedAlbumCovers.isEmpty() && !body.isEmpty())
      requestedAlbumCovers = jsonStringField(body, "albumCovers");
    String requestedLastFmKey = argument("lastFmApiKey");
    if (requestedLastFmKey.isEmpty() && !body.isEmpty())
      requestedLastFmKey = jsonStringField(body, "lastFmApiKey");
    // A missing Last.fm key only prevents album-cover activation.  Other
    // settings in this combined request must still be allowed to save.
    if ((requestedAlbumCovers == "true" || requestedAlbumCovers == "1") &&
        requestedLastFmKey.isEmpty()) {
      requestedAlbumCovers = "false";
    }
    String timezone = argument("timezone");
    if (timezone.isEmpty() && !body.isEmpty())
      timezone = jsonStringField(body, "timezone");
    if (!radio_.setTimezone(timezone)) {
      server_.send(400, kJson,
                   "{\"ok\":false,\"error\":\"invalid timezone\"}");
      return;
    }
    bool backgroundEnabled = radio_.backgroundEnabled();
    String backgroundEnabledValue = argument("backgroundEnabled");
    if (backgroundEnabledValue.isEmpty() && !body.isEmpty())
      backgroundEnabledValue = jsonStringField(body, "backgroundEnabled");
    if (!backgroundEnabledValue.isEmpty()) {
      backgroundEnabled =
          backgroundEnabledValue == "true" || backgroundEnabledValue == "1";
    }
    String backgroundPath = argument("backgroundPath");
    if (backgroundPath.isEmpty() && !body.isEmpty())
      backgroundPath = jsonStringField(body, "backgroundPath");
    String backgroundOpacityValue = argument("backgroundOpacity");
    if (backgroundOpacityValue.isEmpty() && !body.isEmpty())
      backgroundOpacityValue = jsonStringField(body, "backgroundOpacity");
    uint8_t backgroundOpacity = radio_.backgroundOpacity();
    if (!backgroundOpacityValue.isEmpty()) {
      backgroundOpacity =
          static_cast<uint8_t>(constrain(backgroundOpacityValue.toInt(), 32, 255));
    }
    if (!radio_.setBackgroundConfig(backgroundEnabled, backgroundPath,
                                    backgroundOpacity)) {
      server_.send(400, kJson,
                   "{\"ok\":false,\"error\":\"invalid background config\"}");
      return;
    }
    bool invertColors = radio_.colorInverted();
    String invertColorsValue = argument("invertColors");
    if (invertColorsValue.isEmpty() && !body.isEmpty())
      invertColorsValue = jsonStringField(body, "invertColors");
    if (!invertColorsValue.isEmpty()) {
      invertColors =
          invertColorsValue == "true" || invertColorsValue == "1";
    }
    radio_.setColorInverted(invertColors);
    bool flipScreen = radio_.screenFlipped();
    String flipScreenValue = argument("flipScreen");
    if (flipScreenValue.isEmpty() && !body.isEmpty())
      flipScreenValue = jsonStringField(body, "flipScreen");
    if (!flipScreenValue.isEmpty()) {
      flipScreen =
          flipScreenValue == "true" || flipScreenValue == "1";
    }
    radio_.setScreenFlipped(flipScreen);
    String visualizerMode = argument("visualizerMode");
    if (visualizerMode.isEmpty() && !body.isEmpty())
      visualizerMode = jsonStringField(body, "visualizerMode");
    if (!visualizerMode.isEmpty()) {
      if (visualizerMode == "vu")
        radio_.setVisualizerMode(1);
      else if (visualizerMode == "off")
        radio_.setVisualizerMode(2);
      else
        radio_.setVisualizerMode(0);
    }
    String headerIp = argument("headerIp");
    if (headerIp.isEmpty() && !body.isEmpty())
      headerIp = jsonStringField(body, "headerIp");
    if (!headerIp.isEmpty()) {
      radio_.setHeaderIpVisible(headerIp == "true" || headerIp == "1");
    }
    String wifiDetails = argument("wifiDetails");
    if (wifiDetails.isEmpty() && !body.isEmpty())
      wifiDetails = jsonStringField(body, "wifiDetails");
    if (!wifiDetails.isEmpty()) {
      radio_.setWifiDetailsVisible(wifiDetails == "true" ||
                                   wifiDetails == "1");
    }
    String volumeGraphic = argument("volumeGraphic");
    if (volumeGraphic.isEmpty() && !body.isEmpty())
      volumeGraphic = jsonStringField(body, "volumeGraphic");
    if (!volumeGraphic.isEmpty()) {
      radio_.setVolumeGraphicVisible(volumeGraphic == "true" ||
                                     volumeGraphic == "1");
    }
    String bufferBar = argument("bufferBar");
    if (bufferBar.isEmpty() && !body.isEmpty())
      bufferBar = jsonStringField(body, "bufferBar");
    if (!bufferBar.isEmpty()) {
      radio_.setBufferBarVisible(bufferBar == "true" ||
                                 bufferBar == "1");
    }
    String diagnostics = argument("diagnostics");
    if (diagnostics.isEmpty() && !body.isEmpty())
      diagnostics = jsonStringField(body, "diagnostics");
    if (!diagnostics.isEmpty()) {
      radio_.setDiagnosticsVisible(diagnostics == "true" ||
                                   diagnostics == "1");
    }
    String albumCovers = argument("albumCovers");
    if (albumCovers.isEmpty() && !body.isEmpty())
      albumCovers = jsonStringField(body, "albumCovers");
    if (requestedAlbumCovers == "false") albumCovers = "false";
    if (!albumCovers.isEmpty()) {
      radio_.setAlbumCoversEnabled(albumCovers == "true" ||
                                   albumCovers == "1");
    }
    String lastFmApiKey = argument("lastFmApiKey");
    if (lastFmApiKey.isEmpty() && !body.isEmpty())
      lastFmApiKey = jsonStringField(body, "lastFmApiKey");
    if (!lastFmApiKey.isEmpty() ||
        (!body.isEmpty() && body.indexOf("\"lastFmApiKey\"") >= 0))
      radio_.setLastFmApiKey(lastFmApiKey);
    WeatherConfig weather = radio_.weatherConfig();
    String weatherEnabled = argument("weatherEnabled");
    if (weatherEnabled.isEmpty() && !body.isEmpty())
      weatherEnabled = jsonStringField(body, "weatherEnabled");
    if (!weatherEnabled.isEmpty()) {
      weather.enabled = weatherEnabled == "true" || weatherEnabled == "1";
    }
    String latitude = argument("latitude");
    if (latitude.isEmpty() && !body.isEmpty())
      latitude = jsonStringField(body, "latitude");
    if (!latitude.isEmpty()) weather.latitude = latitude.toFloat();
    String longitude = argument("longitude");
    if (longitude.isEmpty() && !body.isEmpty())
      longitude = jsonStringField(body, "longitude");
    if (!longitude.isEmpty()) weather.longitude = longitude.toFloat();
    String intervalMinutes = argument("intervalMinutes");
    if (intervalMinutes.isEmpty() && !body.isEmpty())
      intervalMinutes = jsonStringField(body, "intervalMinutes");
    if (!intervalMinutes.isEmpty())
      weather.intervalMinutes = static_cast<uint16_t>(intervalMinutes.toInt());
    String weatherMode = argument("weatherMode");
    if (weatherMode.isEmpty() && !body.isEmpty())
      weatherMode = jsonStringField(body, "weatherMode");
    if (!weatherMode.isEmpty()) {
      if (weatherMode == "today")
        weather.mode = WeatherDisplayMode::Today;
      else if (weatherMode == "tomorrow")
        weather.mode = WeatherDisplayMode::Tomorrow;
      else
        weather.mode = WeatherDisplayMode::Current;
    }
    if (!radio_.setWeatherConfig(weather)) {
      server_.send(400, kJson,
                   "{\"ok\":false,\"error\":\"invalid weather config\"}");
      return;
    }
    RadioController::ClockTtsConfig clockTts = radio_.clockTtsConfig();
    String clockTtsEnabled = argument("clockTtsEnabled");
    if (clockTtsEnabled.isEmpty() && !body.isEmpty())
      clockTtsEnabled = jsonStringField(body, "clockTtsEnabled");
    if (!clockTtsEnabled.isEmpty()) {
      clockTts.enabled =
          clockTtsEnabled == "true" || clockTtsEnabled == "1";
    }
    String clockTtsLanguage = argument("clockTtsLanguage");
    if (clockTtsLanguage.isEmpty() && !body.isEmpty())
      clockTtsLanguage = jsonStringField(body, "clockTtsLanguage");
    if (!clockTtsLanguage.isEmpty()) clockTts.language = clockTtsLanguage;
    String clockTtsInterval = argument("clockTtsInterval");
    if (clockTtsInterval.isEmpty() && !body.isEmpty())
      clockTtsInterval = jsonStringField(body, "clockTtsInterval");
    if (!clockTtsInterval.isEmpty()) {
      const int interval = clockTtsInterval.toInt();
      clockTts.intervalMinutes =
          static_cast<uint16_t>(interval > 0 ? interval : 1);
    }
    String clockTtsOnlyNoStream = argument("clockTtsOnlyWhenNoStream");
    if (clockTtsOnlyNoStream.isEmpty() && !body.isEmpty())
      clockTtsOnlyNoStream =
          jsonStringField(body, "clockTtsOnlyWhenNoStream");
    if (!clockTtsOnlyNoStream.isEmpty()) {
      clockTts.onlyWhenNoStream =
          clockTtsOnlyNoStream == "true" || clockTtsOnlyNoStream == "1";
    }
    String clockTtsQuietEnabled = argument("clockTtsQuietHoursEnabled");
    if (clockTtsQuietEnabled.isEmpty() && !body.isEmpty())
      clockTtsQuietEnabled =
          jsonStringField(body, "clockTtsQuietHoursEnabled");
    if (!clockTtsQuietEnabled.isEmpty()) {
      clockTts.quietHoursEnabled =
          clockTtsQuietEnabled == "true" || clockTtsQuietEnabled == "1";
    }
    String clockTtsQuietFrom = argument("clockTtsQuietFromMinutes");
    if (clockTtsQuietFrom.isEmpty() && !body.isEmpty())
      clockTtsQuietFrom = jsonStringField(body, "clockTtsQuietFromMinutes");
    if (!clockTtsQuietFrom.isEmpty()) {
      clockTts.quietFromMinutes =
          static_cast<uint16_t>(clockTtsQuietFrom.toInt());
    }
    String clockTtsQuietTo = argument("clockTtsQuietToMinutes");
    if (clockTtsQuietTo.isEmpty() && !body.isEmpty())
      clockTtsQuietTo = jsonStringField(body, "clockTtsQuietToMinutes");
    if (!clockTtsQuietTo.isEmpty()) {
      clockTts.quietToMinutes =
          static_cast<uint16_t>(clockTtsQuietTo.toInt());
    }
    if (!radio_.setClockTtsConfig(clockTts)) {
      server_.send(400, kJson,
                   "{\"ok\":false,\"error\":\"invalid clock tts config\"}");
      return;
    }
    server_.send(200, kJson,
                 "{\"ok\":true,\"timezone\":\"" +
                     jsonEscape(radio_.timezone()) +
                     "\",\"background\":{\"enabled\":" +
                     String(radio_.backgroundEnabled() ? "true" : "false") +
                     ",\"path\":\"" + jsonEscape(radio_.backgroundPath()) +
                     "\",\"opacity\":" + String(radio_.backgroundOpacity()) +
                     ",\"invertColors\":" +
                     String(radio_.colorInverted() ? "true" : "false") +
                     ",\"flipScreen\":" +
                     String(radio_.screenFlipped() ? "true" : "false") +
                     "},\"visualizer\":{\"mode\":\"" +
                     visualizerModeName(radio_.visualizerMode()) +
                     "\"},\"display\":{\"headerIp\":" +
                     String(radio_.headerIpVisible() ? "true" : "false") +
                     ",\"wifiDetails\":" +
                     String(radio_.wifiDetailsVisible() ? "true" : "false") +
                     ",\"volumeGraphic\":" +
                     String(radio_.volumeGraphicVisible() ? "true" : "false") +
                     ",\"bufferBar\":" +
                     String(radio_.bufferBarVisible() ? "true" : "false") +
                     ",\"diagnostics\":" +
                     String(radio_.diagnosticsVisible() ? "true" : "false") +
                     ",\"albumCovers\":" +
                     String(radio_.albumCoversEnabled() ? "true" : "false") +
                     "},\"weather\":{\"enabled\":" +
                     String(weather.enabled ? "true" : "false") +
                     ",\"latitude\":" + String(weather.latitude, 4) +
                     ",\"longitude\":" + String(weather.longitude, 4) +
                     ",\"intervalMinutes\":" +
                     String(weather.intervalMinutes) +
                     ",\"mode\":\"" +
                     String(weather.mode == WeatherDisplayMode::Today
                                ? "today"
                                : weather.mode == WeatherDisplayMode::Tomorrow
                                      ? "tomorrow"
                                      : "current") +
                     "\"},\"clockTts\":{\"enabled\":" +
                     String(clockTts.enabled ? "true" : "false") +
                     ",\"language\":\"" + jsonEscape(clockTts.language) +
                     "\",\"intervalMinutes\":" +
                     String(clockTts.intervalMinutes) +
                     ",\"onlyWhenNoStream\":" +
                     String(clockTts.onlyWhenNoStream ? "true" : "false") +
                     ",\"quietHoursEnabled\":" +
                     String(clockTts.quietHoursEnabled ? "true" : "false") +
                     ",\"quietFromMinutes\":" +
                     String(clockTts.quietFromMinutes) +
                     ",\"quietToMinutes\":" +
                     String(clockTts.quietToMinutes) + "}}");
  });
  server_.on("/api/tts", HTTP_POST, [this]() {
    const String body = server_.hasArg("plain") ? server_.arg("plain") : "";
    String text = argument("text");
    if (text.isEmpty() && !body.isEmpty())
      text = jsonStringField(body, "text");
    String language = argument("language");
    if (language.isEmpty() && !body.isEmpty())
      language = jsonStringField(body, "language");
    const bool ok = radio_.forceClockTts(text, language);
    server_.send(ok ? 200 : 409, kJson,
                 ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });
  server_.on("/api/toggle", HTTP_POST, [this]() {
    server_.send(radio_.togglePause() ? 200 : 409, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/next", HTTP_POST, [this]() {
    server_.send(radio_.nextStation() ? 200 : 400, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/prev", HTTP_POST, [this]() {
    server_.send(radio_.previousStation() ? 200 : 400, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/track_next", HTTP_POST, [this]() {
    server_.send(radio_.nextTrack() ? 200 : 409, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/track_prev", HTTP_POST, [this]() {
    server_.send(radio_.previousTrack() ? 200 : 409, kJson,
                 "{\"ok\":true}");
  });
  server_.on("/api/reset", HTTP_POST, [this]() {
    server_.send(200, kJson, "{\"ok\":true}");
    restartPending_ = true;
    restartAt_ = millis() + 500;
  });

  server_.on("/api/background/upload", HTTP_POST,
             [this]() { backgroundUploadFinished(); },
             [this]() { backgroundUploadChunk(); });
  server_.on("/api/logo/upload", HTTP_POST,
             [this]() { logoUploadFinished(); },
             [this]() { logoUploadChunk(); });
  server_.on("/api/artwork/cache", HTTP_POST,
             [this]() { artworkCacheFinished(); },
             [this]() { artworkCacheChunk(); });
  server_.on("/api/artwork/proxy", HTTP_GET,
             [this]() { artworkProxy(); });
  server_.onNotFound([this]() { notFound(); });
}

void RadioWebServer::serveFile(const String& path,
                               const String& contentType) {
  File file = LittleFS.open(path, FILE_READ);
  if (!file) {
    server_.send(404, "text/plain; charset=utf-8", Language::text("Nincs ilyen fájl."));
    return;
  }
  if (path.startsWith("/web/")) {
    server_.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
    server_.sendHeader("Pragma", "no-cache");
    server_.sendHeader("Expires", "0");
  }
  server_.streamFile(file, contentType);
  file.close();
}

void RadioWebServer::serveHome() {
  if (radio_.wifi().accessPointMode()) {
    serveWifiForm();
  } else {
    serveFile(String("/web/index_") + radio_.uiLanguage() + ".html", "text/html; charset=utf-8");
  }
}

void RadioWebServer::serveWifiForm() {
  String page =
      "<!doctype html><html lang='hu'><meta charset='utf-8'>"
      "<meta name='viewport' content='width=device-width,initial-scale=1'>"
      "<title>Moon Radio Wi-Fi</title><style>"
      "body{font-family:sans-serif;background:#080b12;color:#f1f5f9;"
      "max-width:420px;margin:40px auto;padding:20px}"
      "input,button{box-sizing:border-box;width:100%;padding:12px;"
      "margin:8px 0;border-radius:8px;border:1px solid #334155}"
      "button{background:#e92b63;color:white;font-weight:bold}</style>"
      "<h1>Moon Radio</h1><p>Wi-Fi hálózat beállítása</p>"
      "<form method='post' action='/api/wifi'>"
      "<input name='ssid' placeholder='Hálózat neve' required>"
      "<input name='password' type='password' placeholder='Jelszó'>"
      "<button type='submit'>Mentés és újraindítás</button></form></html>";
  page.replace("lang='hu'", String("lang='") + Language::code() + "'");
  page.replace("Wi-Fi hálózat beállítása", Language::text("Wi-Fi hálózat beállítása"));
  page.replace("Hálózat neve", Language::text("Hálózat neve"));
  page.replace("Jelszó", Language::text("Jelszó"));
  page.replace("Mentés és újraindítás", Language::text("Mentés és újraindítás"));
  server_.send(200, "text/html; charset=utf-8", page);
}

void RadioWebServer::sendStations() {
  String json;
  json.reserve(4096);
  json = "{\"stations\":[";
  const auto& stations = radio_.stations().stations();
  for (size_t index = 0; index < stations.size(); ++index) {
    if (index) json += ',';
    const Station& station = stations[index];
    json += "{\"name\":\"" + jsonEscape(station.name) +
            "\",\"url\":\"" + jsonEscape(station.url) +
            "\",\"logo\":\"" + jsonEscape(station.logoName) +
            "\",\"homepage\":\"" + jsonEscape(station.homepage) + "\"}";
  }
  const AudioSnapshot audio = radio_.audioSnapshot();
  json += "],\"currentIndex\":" + String(radio_.currentIndex());
  json += ",\"volume\":" + String(radio_.volume());
  json += ",\"paused\":" + String(audio.paused ? "true" : "false");
  json += ",\"stationName\":\"" + jsonEscape(audio.stationName) + "\"";
  json += ",\"title\":\"" + jsonEscape(audio.streamTitle) + "\"";
  json += ",\"artist\":\"\",\"codec\":\"" + jsonEscape(audio.codec) + "\"";
  json += ",\"bitrate\":" + String(audio.bitrateKbps) + "}";
  server_.send(200, kJson, json);
}

void RadioWebServer::sendPresets() {
  String json;
  json.reserve(2048);
  json = "{\"bank\":" + String(radio_.presetBank()) + ",\"banks\":[";
  for (uint8_t bank = 0; bank < PresetStore::kBankCount; ++bank) {
    if (bank) json += ',';
    json += "\"" + jsonEscape(radio_.presetBankLabel(bank)) + "\"";
  }
  json += "],\"slots\":[";
  for (uint8_t slot = 0; slot < PresetStore::kSlotCount; ++slot) {
    if (slot) json += ',';
    const RadioPreset* preset = radio_.presetSlot(slot);
    json += "{\"name\":\"" + jsonEscape(preset ? preset->name : String()) +
            "\",\"url\":\"" + jsonEscape(preset ? preset->url : String()) + "\"}";
  }
  const Station* current = radio_.currentStation();
  json += "],\"canSave\":" + String(current ? "true" : "false");
  json += ",\"currentStation\":\"" +
          jsonEscape(current ? current->name : String()) + "\"";
  json += ",\"currentUrl\":\"" +
          jsonEscape(current ? current->url : String()) + "\"}";
  server_.send(200, kJson, json);
}

void RadioWebServer::sendStatus() {
  const AudioSnapshot audio = radio_.audioSnapshot();
  String json = "{\"currentIndex\":" + String(radio_.currentIndex());
  json += ",\"source\":\"" + String(radio_.dlnaMode() ? "dlna" : radio_.sdMode() ? "sd" : "radio") + "\"";
  json += ",\"volume\":" + String(radio_.volume());
  json += ",\"paused\":" + String(audio.paused ? "true" : "false");
  json += ",\"stationName\":\"" + jsonEscape(audio.stationName) + "\"";
  json += ",\"artist\":\"\",\"title\":\"" +
          jsonEscape(audio.streamTitle) + "\"";
  json += ",\"codec\":\"" + jsonEscape(audio.codec) + "\"";
  json += ",\"bitrate\":" + String(audio.bitrateKbps);
  json += ",\"status\":\"" + jsonEscape(audio.statusText) + "\"";
  json += ",\"state\":\"" + jsonEscape(audio.stateCode) + "\"";
  json += ",\"initialized\":" +
          String(audio.initialized ? "true" : "false");
  json += ",\"commandQueued\":" +
          String(audio.commandQueued ? "true" : "false");
  json += ",\"connectAttempted\":" +
          String(audio.connectAttempted ? "true" : "false");
  json += ",\"tcpConnected\":" +
          String(audio.tcpConnected ? "true" : "false");
  json += ",\"running\":" + String(audio.running ? "true" : "false");
  json += ",\"connecting\":" +
          String(audio.connecting ? "true" : "false");
  json += ",\"bufferFilled\":" + String(audio.bufferFilledBytes);
  json += ",\"bufferPercent\":" + String(audio.bufferPercent);
  json += ",\"sampleRate\":" + String(audio.sampleRate);
  json += ",\"bitsPerSample\":" + String(audio.bitsPerSample);
  const DiagnosticsSnapshot diagnostics = radio_.diagnostics();
  json += ",\"cpu0\":" + String(diagnostics.cpu0Percent);
  json += ",\"cpu1\":" + String(diagnostics.cpu1Percent);
  json += ",\"cpuValid\":" +
          String(diagnostics.cpuValid ? "true" : "false");
  json += ",\"temperatureC\":" +
          String(diagnostics.temperatureValid ? diagnostics.temperatureC
                                              : -999.0f, 1);
  json += ",\"freeInternalHeap\":" +
          String(diagnostics.freeInternalHeap);
  json += ",\"freePsram\":" + String(diagnostics.freePsram);
  json += ",\"cpuMHz\":" + String(diagnostics.cpuFrequencyMhz);
  json += ",\"logoSource\":\"" +
          jsonEscape(radio_.logos().currentSource()) + "\"";
  json += ",\"logoPath\":\"" + jsonEscape(radio_.logos().currentPath()) +
          "\"";
  json += ",\"logoNeedsBrowserImport\":" +
          String(radio_.logos().needsBrowserImport() ? "true" : "false");
  json += ",\"url\":\"" + jsonEscape(radio_.currentPlayUrl()) + "\"";
  json += ",\"playlist\":" +
          String(radio_.playlistActive() ? "true" : "false");
  json += ",\"trackIndex\":" + String(radio_.playlistIndex());
  json += ",\"trackCount\":" + String(radio_.playlistCount()) + "}";
  server_.send(200, kJson, json);
}

void RadioWebServer::sendSdDirectory(bool includeAll) {
  if (radio_.fsMaintenance()) {
    server_.send(409, kJson, "{\"error\":\"Maintenance\"}");
    return;
  }
  String path;
  const long offset = argument("offset").toInt();
  if (offset < 0 || offset > 100000 || !SdLibrary::normalize(argument("path"), path)) {
    server_.send(400, kJson, "{\"error\":\"Invalid path or offset\"}");
    return;
  }
  std::vector<SdLibrary::Entry> entries;
  bool more = false;
  if (!radio_.sdLibrary().list(path, offset, entries, more, includeAll)) {
    server_.send(503, kJson, "{\"error\":\"SD unavailable or directory unreadable\"}");
    return;
  }
  String json = "{\"path\":\"" + jsonEscape(path) + "\",\"entries\":[";
  for (size_t i = 0; i < entries.size(); ++i) {
    if (i) json += ',';
    const auto& entry = entries[i];
    json += "{\"name\":\"" + jsonEscape(entry.name) + "\",\"path\":\"" +
            jsonEscape(entry.path) + "\",\"directory\":" +
            String(entry.directory ? "true" : "false") +
            ",\"size\":" + String(static_cast<unsigned long>(entry.size)) +
            ",\"playable\":" + String(!entry.directory && SdLibrary::supported(entry.name) ? "true" : "false") + "}";
  }
  json += "],\"more\":" + String(more ? "true" : "false") +
          ",\"nextOffset\":" + String(offset + entries.size()) + "}";
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, kJson, json);
}

void RadioWebServer::sdMkdir() {
  String path;
  if (!sdManagedPath(argument("path"), path)) { server_.send(400, kJson, "{\"error\":\"invalid path\"}"); return; }
  if (!radio_.sdWriteAllowed()) { server_.send(409, kJson, "{\"error\":\"busy\"}"); return; }
  if (!radio_.sdLibrary().mount()) { server_.send(503, kJson, "{\"error\":\"card\"}"); return; }
  auto& fs = radio_.sdLibrary().filesystem();
  if (fs.exists(path)) { server_.send(409, kJson, "{\"error\":\"exists\"}"); return; }
  if (!sdDirectoryExists(fs, sdParent(path)) || !fs.mkdir(path)) {
    server_.send(500, kJson, "{\"error\":\"mkdir\"}"); return;
  }
  radio_.sdContentChanged();
  server_.send(200, kJson, "{\"ok\":true}");
}

void RadioWebServer::sdDelete() {
  String path;
  if (!sdManagedPath(argument("path"), path)) { server_.send(400, kJson, "{\"error\":\"invalid path\"}"); return; }
  if (!radio_.sdWriteAllowed()) { server_.send(409, kJson, "{\"error\":\"busy\"}"); return; }
  if (!radio_.sdLibrary().mount()) { server_.send(503, kJson, "{\"error\":\"card\"}"); return; }
  auto& fs = radio_.sdLibrary().filesystem();
  std::vector<String> files, dirs;
  size_t pathBytes = 0;
  if (!collectSdRemoveTargets(fs, path, 0, pathBytes, files, dirs)) {
    server_.send(400, kJson, "{\"error\":\"delete preflight\"}"); return;
  }
  bool ok = true;
  for (const String& file : files) { if (!fs.remove(file)) { ok = false; break; } delay(0); }
  if (ok) for (const String& dir : dirs) { if (!fs.rmdir(dir)) { ok = false; break; } delay(0); }
  radio_.sdContentChanged();
  server_.send(ok ? 200 : 500, kJson, ok ? "{\"ok\":true}" : "{\"error\":\"partial delete\"}");
}

void RadioWebServer::sdDownload() {
  String path;
  if (!sdManagedPath(argument("path"), path)) { server_.send(400, kJson, "{\"error\":\"invalid path\"}"); return; }
  if (!radio_.sdWriteAllowed()) { server_.send(409, kJson, "{\"error\":\"busy\"}"); return; }
  if (!radio_.sdLibrary().mount()) { server_.send(503, kJson, "{\"error\":\"card\"}"); return; }
  File file = radio_.sdLibrary().filesystem().open(path, FILE_READ);
  if (!file || file.isDirectory()) { if (file) file.close(); server_.send(404, kJson, "{\"error\":\"not found\"}"); return; }
  server_.sendHeader("Content-Disposition", "attachment");
  server_.streamFile(file, "application/octet-stream");
  file.close();
}

void RadioWebServer::sdCopyStart() {
  String source, destination;
  if (!sdManagedPath(argument("source"), source) || !sdManagedPath(argument("destination"), destination)) {
    server_.send(400, kJson, "{\"error\":\"invalid path\"}"); return;
  }
  if (!radio_.sdWriteAllowed()) { server_.send(409, kJson, "{\"error\":\"busy\"}"); return; }
  if (!radio_.sdLibrary().mount()) { server_.send(503, kJson, "{\"error\":\"card\"}"); return; }
  auto& fs = radio_.sdLibrary().filesystem();
  if (fs.exists(destination)) { server_.send(409, kJson, "{\"error\":\"exists\"}"); return; }
  if (!sdDirectoryExists(fs, sdParent(destination))) { server_.send(404, kJson, "{\"error\":\"not found\"}"); return; }
  sdCopySource_ = fs.open(source, FILE_READ);
  if (!sdCopySource_ || sdCopySource_.isDirectory()) {
    if (sdCopySource_) sdCopySource_.close();
    server_.send(404, kJson, "{\"error\":\"not found\"}"); return;
  }
  sdCopyTemporary_ = (sdParent(destination) == "/" ? String() : sdParent(destination)) +
                     "/.moon-sd-" + String(esp_random(), HEX) + ".tmp";
  if (fs.exists(sdCopyTemporary_)) { sdCopySource_.close(); server_.send(409, kJson, "{\"error\":\"temporary\"}"); return; }
  sdCopyTarget_ = fs.open(sdCopyTemporary_, FILE_WRITE);
  if (!sdCopyTarget_) { sdCopySource_.close(); server_.send(507, kJson, "{\"error\":\"write\"}"); return; }
  sdCopyBuffer_ = static_cast<uint8_t*>(heap_caps_malloc(kSdCopyBufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!sdCopyBuffer_) {
    sdCopySource_.close(); sdCopyTarget_.close(); fs.remove(sdCopyTemporary_);
    server_.send(503, kJson, "{\"error\":\"memory\"}"); return;
  }
  sdCopyDestination_ = destination;
  sdCopyTotal_ = sdCopySource_.size(); sdCopyBytes_ = 0;
  sdCopyError_ = ""; sdCopyComplete_ = false; sdCopyBusy_ = true;
  radio_.setSdWriteBusy(true);
  server_.send(202, kJson, "{\"ok\":true}");
}

void RadioWebServer::sdCopyStep() {
  if (!sdCopyBusy_) return;
  auto& fs = radio_.sdLibrary().filesystem();
  if (sdCopyBytes_ < sdCopyTotal_) {
    const size_t wanted = min<size_t>(kSdCopyBufferSize, sdCopyTotal_ - sdCopyBytes_);
    const size_t read = sdCopySource_.read(sdCopyBuffer_, wanted);
    if (read == 0 || sdCopyTarget_.write(sdCopyBuffer_, read) != read) sdCopyError_ = "write";
    else sdCopyBytes_ += read;
  }
  if (sdCopyError_.isEmpty() && sdCopyBytes_ < sdCopyTotal_) return;
  sdCopySource_.close();
  sdCopyTarget_.flush();
  if (sdCopyTarget_.getWriteError()) sdCopyError_ = "write";
  sdCopyTarget_.close();
  if (sdCopyError_.isEmpty()) {
    File check = fs.open(sdCopyTemporary_, FILE_READ);
    if (!check || check.size() != sdCopyTotal_) sdCopyError_ = "write";
    if (check) check.close();
  }
  if (sdCopyError_.isEmpty() && (fs.exists(sdCopyDestination_) ||
      !fs.rename(sdCopyTemporary_, sdCopyDestination_))) sdCopyError_ = "commit";
  if (!sdCopyError_.isEmpty()) fs.remove(sdCopyTemporary_);
  else radio_.sdContentChanged();
  free(sdCopyBuffer_); sdCopyBuffer_ = nullptr;
  sdCopyBusy_ = false; sdCopyComplete_ = sdCopyError_.isEmpty();
  radio_.setSdWriteBusy(false);
}

void RadioWebServer::sdCopyStatus() {
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, kJson, "{\"busy\":" + String(sdCopyBusy_ ? "true" : "false") +
      ",\"complete\":" + String(sdCopyComplete_ ? "true" : "false") +
      ",\"bytes\":" + String(static_cast<unsigned long>(sdCopyBytes_)) +
      ",\"total\":" + String(static_cast<unsigned long>(sdCopyTotal_)) +
      ",\"error\":\"" + jsonEscape(sdCopyError_) + "\"}");
}

void RadioWebServer::sdUploadChunk() {
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (sdUploadStarted_) { sdUploadError_ = "multiple"; return; }
    sdUploadStarted_ = true; sdUploadComplete_ = false; sdUploadOwnsLock_ = false; sdUploadBytes_ = 0;
    sdUploadPath_ = ""; sdUploadTemporary_ = ""; sdUploadError_ = ""; sdUploadStatus_ = 400;
    if (!sdManagedPath(argument("path"), sdUploadPath_)) { sdUploadError_ = "invalid path"; return; }
    if (!radio_.sdWriteAllowed()) { sdUploadError_ = "busy"; sdUploadStatus_ = 409; return; }
    if (!radio_.sdLibrary().mount()) { sdUploadError_ = "card"; sdUploadStatus_ = 503; return; }
    auto& fs = radio_.sdLibrary().filesystem();
    if (fs.exists(sdUploadPath_)) { sdUploadError_ = "exists"; sdUploadStatus_ = 409; return; }
    if (!sdDirectoryExists(fs, sdParent(sdUploadPath_))) { sdUploadError_ = "not found"; sdUploadStatus_ = 404; return; }
    sdUploadTemporary_ = (sdParent(sdUploadPath_) == "/" ? String() : sdParent(sdUploadPath_)) +
                         "/.moon-sd-" + String(esp_random(), HEX) + ".tmp";
    if (fs.exists(sdUploadTemporary_)) { sdUploadTemporary_ = ""; sdUploadError_ = "temporary"; sdUploadStatus_ = 409; return; }
    sdUploadFile_ = fs.open(sdUploadTemporary_, FILE_WRITE);
    if (!sdUploadFile_) { sdUploadError_ = "write"; sdUploadStatus_ = 507; return; }
    radio_.setSdWriteBusy(true);
    sdUploadOwnsLock_ = true;
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    sdUploadBytes_ += upload.currentSize;
    if (sdUploadError_.isEmpty() && (!sdUploadFile_ || sdUploadFile_.write(upload.buf, upload.currentSize) != upload.currentSize)) {
      sdUploadError_ = "write"; sdUploadStatus_ = 507;
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (sdUploadFile_) {
      sdUploadFile_.flush();
      if (sdUploadFile_.getWriteError()) { sdUploadError_ = "write"; sdUploadStatus_ = 507; }
      sdUploadFile_.close();
    }
    if (sdUploadError_.isEmpty()) {
      File check = radio_.sdLibrary().filesystem().open(sdUploadTemporary_, FILE_READ);
      if (!check || check.size() != sdUploadBytes_ || upload.totalSize != sdUploadBytes_) {
        sdUploadError_ = "write"; sdUploadStatus_ = 500;
      }
      if (check) check.close();
    }
    sdUploadComplete_ = sdUploadError_.isEmpty();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (sdUploadFile_) sdUploadFile_.close();
    if (!sdUploadTemporary_.isEmpty()) radio_.sdLibrary().filesystem().remove(sdUploadTemporary_);
    sdUploadError_ = "interrupted"; sdUploadStatus_ = 400;
    sdUploadStarted_ = sdUploadComplete_ = false;
    if (sdUploadOwnsLock_) radio_.setSdWriteBusy(false);
    sdUploadOwnsLock_ = false;
  }
}

void RadioWebServer::sdUploadFinished() {
  if (!sdUploadStarted_ || !sdUploadComplete_) {
    if (sdUploadError_.isEmpty()) sdUploadError_ = "incomplete";
  } else if (sdUploadError_.isEmpty()) {
    auto& fs = radio_.sdLibrary().filesystem();
    if (fs.exists(sdUploadPath_) || !fs.rename(sdUploadTemporary_, sdUploadPath_)) {
      sdUploadStatus_ = 500; sdUploadError_ = "commit";
    }
  }
  const bool ok = sdUploadError_.isEmpty();
  if (!ok && !sdUploadTemporary_.isEmpty()) radio_.sdLibrary().filesystem().remove(sdUploadTemporary_);
  if (ok) radio_.sdContentChanged();
  if (sdUploadOwnsLock_) radio_.setSdWriteBusy(false);
  sdUploadOwnsLock_ = false;
  server_.send(ok ? 200 : sdUploadStatus_, kJson,
               ok ? String("{\"ok\":true}") : String("{\"error\":\"") + jsonEscape(sdUploadError_) + "\"}");
  sdUploadStarted_ = sdUploadComplete_ = false;
  sdUploadTemporary_ = "";
}

void RadioWebServer::sendBuffer() {
  const size_t total = radio_.bufferSize();
  const size_t filled = radio_.bufferFilled();
  const unsigned percent =
      total ? static_cast<unsigned>((filled * 100U) / total) : 0;
  const String json = "{\"percent\":" + String(percent) +
                      ",\"filled\":" + String(filled) +
                      ",\"free\":" + String(radio_.bufferFree()) +
                      ",\"total\":" + String(total) + "}";
  server_.send(200, kJson, json);
}

void RadioWebServer::sendCurrentLogo() {
  String path = radio_.logos().currentPath();
  // Az album-borító thumbnail PSRAM-ban van, nem a LittleFS-en.
  struct PsramDeleter {
    void operator()(uint8_t* pointer) const { heap_caps_free(pointer); }
  };
  std::unique_ptr<uint8_t, PsramDeleter> memoryPixels;
  if (memory_artwork::contains(path)) {
    memoryPixels.reset(static_cast<uint8_t*>(
        heap_caps_malloc(memory_artwork::kPixelBytes,
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    if (memoryPixels &&
        !memory_artwork::copyPixels(path, memoryPixels.get()))
      memoryPixels.reset();
  }
  if (!memoryPixels && (path.isEmpty() || !LittleFS.exists(path))) {
    path = "/logos/nologo.png";
  }
  if (!memoryPixels && !LittleFS.exists(path)) {
    server_.send(404, "text/plain; charset=utf-8", Language::text("Nincs logó."));
    return;
  }

  String lower = path;
  lower.toLowerCase();
  if (!lower.endsWith(".sr565")) {
    server_.sendHeader("Cache-Control", "no-cache");
    serveFile(path, contentTypeFor(path));
    return;
  }

  File file;
  bool valid = false;
  uint16_t width = 0;
  uint16_t height = 0;
  if (memoryPixels) {
    valid = true;
    width = memory_artwork::kThumbnailSize;
    height = memory_artwork::kThumbnailSize;
  } else {
    file = LittleFS.open(path, FILE_READ);
    uint8_t sourceHeader[8]{};
    valid = file && file.read(sourceHeader, sizeof(sourceHeader)) ==
                        sizeof(sourceHeader) &&
            sourceHeader[0] == 'S' && sourceHeader[1] == 'R' &&
            sourceHeader[2] == '5' && sourceHeader[3] == '7';
    if (valid) {
      width = static_cast<uint16_t>(sourceHeader[4] | (sourceHeader[5] << 8));
      height =
          static_cast<uint16_t>(sourceHeader[6] | (sourceHeader[7] << 8));
    }
  }
  const size_t sourceBytes = static_cast<size_t>(width) * height * 2;
  if (!valid || width == 0 || height == 0 ||
      (!memoryPixels && file.size() != 8 + sourceBytes)) {
    if (file) file.close();
    server_.send(404, "text/plain; charset=utf-8", Language::text("Hibás logó."));
    return;
  }

  const size_t rowBytes = (static_cast<size_t>(width) * 3 + 3) & ~3U;
  const size_t imageBytes = rowBytes * height;
  const size_t responseBytes = 54 + imageBytes;
  uint8_t bmpHeader[54]{};
  auto writeLe16 = [](uint8_t* target, uint16_t value) {
    target[0] = static_cast<uint8_t>(value);
    target[1] = static_cast<uint8_t>(value >> 8);
  };
  auto writeLe32 = [](uint8_t* target, uint32_t value) {
    target[0] = static_cast<uint8_t>(value);
    target[1] = static_cast<uint8_t>(value >> 8);
    target[2] = static_cast<uint8_t>(value >> 16);
    target[3] = static_cast<uint8_t>(value >> 24);
  };
  bmpHeader[0] = 'B';
  bmpHeader[1] = 'M';
  writeLe32(bmpHeader + 2, responseBytes);
  writeLe32(bmpHeader + 10, 54);
  writeLe32(bmpHeader + 14, 40);
  writeLe32(bmpHeader + 18, width);
  // Negatív magasság: a fájlban tárolt felső sor marad felül.
  writeLe32(bmpHeader + 22,
            static_cast<uint32_t>(-static_cast<int32_t>(height)));
  writeLe16(bmpHeader + 26, 1);
  writeLe16(bmpHeader + 28, 24);
  writeLe32(bmpHeader + 34, imageBytes);

  server_.sendHeader("Cache-Control", "no-cache");
  server_.setContentLength(responseBytes);
  server_.send(200, "image/bmp", "");
  WiFiClient client = server_.client();
  if (client.write(bmpHeader, sizeof(bmpHeader)) != sizeof(bmpHeader)) {
    file.close();
    return;
  }

  std::unique_ptr<uint8_t[]> sourceRow(new (std::nothrow)
                                           uint8_t[width * 2]);
  std::unique_ptr<uint8_t[]> bmpRow(
      new (std::nothrow) uint8_t[rowBytes]);
  if (!sourceRow || !bmpRow) {
    file.close();
    return;
  }
  for (uint16_t y = 0; y < height && client.connected(); ++y) {
    if (memoryPixels) {
      memcpy(sourceRow.get(),
             memoryPixels.get() + static_cast<size_t>(y) * width * 2,
             static_cast<size_t>(width) * 2);
    } else if (file.read(sourceRow.get(), width * 2) != width * 2) {
      break;
    }
    memset(bmpRow.get(), 0, rowBytes);
    for (uint16_t x = 0; x < width; ++x) {
      // Az SR565 bájtcserélt RGB565, ahogy az LVGL-kijelző is használja.
      const uint16_t pixel =
          static_cast<uint16_t>((sourceRow[x * 2] << 8) |
                                sourceRow[x * 2 + 1]);
      const uint8_t red =
          static_cast<uint8_t>(((pixel >> 11) & 0x1F) * 255 / 31);
      const uint8_t green =
          static_cast<uint8_t>(((pixel >> 5) & 0x3F) * 255 / 63);
      const uint8_t blue =
          static_cast<uint8_t>((pixel & 0x1F) * 255 / 31);
      bmpRow[x * 3] = blue;
      bmpRow[x * 3 + 1] = green;
      bmpRow[x * 3 + 2] = red;
    }
    if (client.write(bmpRow.get(), rowBytes) != rowBytes) break;
    delay(0);
  }
  file.close();
}

void RadioWebServer::sendBackgrounds() {
  String json;
  json.reserve(1024);
  json = "{\"items\":[";
  bool first = true;

  File dir = LittleFS.open("/backgrounds");
  if (dir && dir.isDirectory()) {
    File entry = dir.openNextFile();
    while (entry) {
      if (!entry.isDirectory()) {
        String path = entry.path();
        if (path.isEmpty()) path = entry.name();
        path.replace("\\", "/");
        String lower = path;
        lower.toLowerCase();
        if (lower.endsWith(".sr565")) {
          if (!first) json += ',';
          first = false;
          String name = path;
          const int slash = name.lastIndexOf('/');
          if (slash >= 0) name.remove(0, slash + 1);
          json += "{\"name\":\"" + jsonEscape(name) +
                  "\",\"path\":\"" + jsonEscape(path) + "\"}";
        }
      }
      entry.close();
      entry = dir.openNextFile();
    }
    dir.close();
  }

  json += "],\"current\":\"" + jsonEscape(radio_.backgroundPath()) + "\"}";
  server_.send(200, kJson, json);
}

void RadioWebServer::deleteBackground() {
  String path;
  if (!normalizeFsPath(argument("path"), path)) {
    server_.send(400, kJson,
                 "{\"ok\":false,\"error\":\"invalid path\"}");
    return;
  }

  String lower = path;
  lower.toLowerCase();
  if (!path.startsWith("/backgrounds/") || !lower.endsWith(".sr565")) {
    server_.send(403, kJson,
                 "{\"ok\":false,\"error\":\"background path only\"}");
    return;
  }

  if (radio_.backgroundEnabled() && path == radio_.backgroundPath()) {
    server_.send(409, kJson,
                 "{\"ok\":false,\"error\":\"active background\"}");
    return;
  }

  File file = LittleFS.open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    server_.send(404, kJson,
                 "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  file.close();

  const bool ok = LittleFS.remove(path);
  Serial.printf("[bg-delete] %s: %s\n", ok ? "torolve" : "hiba",
                path.c_str());
  server_.send(ok ? 200 : 500, kJson,
               ok ? "{\"ok\":true}"
                  : "{\"ok\":false,\"error\":\"delete failed\"}");
}

void RadioWebServer::fsPing() {
  const bool ready = radio_.enterFsMaintenance();
  server_.send(
      ready ? 200 : 503, kJson,
      ready ? "{\"ok\":true,\"filesystem\":\"LittleFS\","
              "\"maintenance\":true}"
            : "{\"ok\":false,\"error\":\"filesystem busy\"}");
}

void RadioWebServer::fsInfo() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  const uint32_t total = static_cast<uint32_t>(LittleFS.totalBytes());
  const uint32_t used = static_cast<uint32_t>(LittleFS.usedBytes());
  const uint32_t free = total > used ? total - used : 0;
  server_.send(200, kJson,
               "{\"ok\":true,\"backend\":\"littlefs\",\"total\":" +
                   String(total) + ",\"used\":" + String(used) +
                   ",\"free\":" + String(free) + "}");
}

void RadioWebServer::fsList() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  // A lista akár sok cache-fájlt is tartalmazhat. Chunkolt válasszal nem kell
  // az egész JSON-t egyszerre a szűk belső heapben tartani.
  server_.sendHeader("Cache-Control", "no-store");
  server_.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server_.send(200, kJson, "");
  String output;
  output.reserve(2304);
  output = "[";
  bool first = true;
  streamFsDirectory("/", first, 0, output);
  output += "]";
  server_.sendContent(output);
}

void RadioWebServer::streamFsDirectory(const String& directory, bool& first,
                                       uint8_t depth, String& output) {
  if (depth > 16) return;
  File root = LittleFS.open(directory);
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }

  // Some Arduino-ESP32/LittleFS combinations can stall when a child
  // directory is opened while its parent iterator is still open. Collect the
  // child paths first, close the parent, and recurse only afterwards.
  std::vector<String> subdirectories;
  File entry = root.openNextFile();
  while (entry) {
    String path = entry.path();
    if (path.isEmpty()) path = entry.name();
    path.replace("\\", "/");
    if (!path.startsWith("/")) {
      String parent = directory;
      while (parent.endsWith("/") && parent.length() > 1)
        parent.remove(parent.length() - 1);
      path = parent == "/" ? "/" + path : parent + "/" + path;
    }
    while (path.indexOf("//") >= 0) path.replace("//", "/");

    const bool isDirectory = entry.isDirectory();
    const size_t size = isDirectory ? 0 : entry.size();
    const time_t lastWrite = entry.getLastWrite();
    const uint32_t mtime =
        static_cast<uint32_t>(lastWrite > 0 ? lastWrite : 0);
    entry.close();

    String item;
    item.reserve(path.length() * 2 + 64);
    item = first ? "{\"name\":\"" : ",{\"name\":\"";
    first = false;
    item += jsonEscape(path) +
           "\",\"path\":\"" + jsonEscape(path) +
           "\",\"size\":" + String(static_cast<uint32_t>(size)) +
           ",\"dir\":" + String(isDirectory ? "true" : "false") +
           ",\"mtime\":" + String(mtime) + "}";
    output += item;
    if (output.length() >= 2048) {
      server_.sendContent(output);
      output = "";
      delay(0);
    }

    if (isDirectory && path != directory) subdirectories.push_back(path);
    entry = root.openNextFile();
  }
  root.close();

  for (const String& path : subdirectories) {
    streamFsDirectory(path, first, depth + 1, output);
  }
}

void RadioWebServer::fsRead() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  String path;
  if (!normalizeFsPath(argument("path"), path)) {
    server_.send(400, kJson,
                 "{\"ok\":false,\"error\":\"invalid path\"}");
    return;
  }
  File file = LittleFS.open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    server_.send(404, kJson,
                 "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  server_.sendHeader("Content-Disposition",
                     "attachment; filename=\"" + String(file.name()) + "\"");
  const size_t total = file.size();
  server_.setContentLength(total);
  server_.send(200, "application/octet-stream", "");
  WiFiClient client = server_.client();
  std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[1024]);
  if (!buffer) {
    file.close();
    return;
  }
  size_t remaining = total;
  while (remaining > 0 && client.connected()) {
    const size_t wanted = min<size_t>(remaining, 1024);
    const size_t read = file.read(buffer.get(), wanted);
    if (read == 0) break;
    size_t sent = 0;
    while (sent < read && client.connected()) {
      const size_t written = client.write(buffer.get() + sent, read - sent);
      if (written == 0) {
        delay(1);
        continue;
      }
      sent += written;
    }
    remaining -= read;
    delay(0);
  }
  file.close();
}

void RadioWebServer::fsUploadChunk() {
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (fsUploadStarted_) {
      fsUploadError_ = "Only one file is accepted per request"; fsUploadStatus_ = 400;
      if (fsUploadFile_) fsUploadFile_.close();
      if (!fsUploadTemporary_.isEmpty()) LittleFS.remove(fsUploadTemporary_);
      return;
    }
    fsUploadStarted_ = true; fsUploadComplete_ = false; fsUploadBytes_ = 0;
    fsUploadPath_ = ""; fsUploadTemporary_ = ""; fsUploadError_ = ""; fsUploadStatus_ = 400;
    if (!radio_.enterFsMaintenance()) {
      fsUploadStatus_ = 503; fsUploadError_ = "Filesystem is busy; retry after maintenance is ready"; return;
    }
    const String requested = server_.hasArg("path") ? server_.arg("path") : upload.filename;
    if (!normalizeFsPath(requested, fsUploadPath_) || fsUploadPath_.startsWith("/.moon-upload-")) {
      fsUploadError_ = "Invalid destination path"; return;
    }
    File target = LittleFS.open(fsUploadPath_, FILE_READ);
    if (target && target.isDirectory()) {
      target.close(); fsUploadStatus_ = 409; fsUploadError_ = "Destination is a directory"; return;
    }
    if (target) target.close();
    if (!ensureParentDirectories(fsUploadPath_)) {
      fsUploadStatus_ = 500; fsUploadError_ = "Cannot create destination directory"; return;
    }
    fsUploadTemporary_ = "/.moon-upload-" + String(esp_random(), HEX) + ".tmp";
    if (LittleFS.exists(fsUploadTemporary_)) {
      fsUploadStatus_ = 409; fsUploadError_ = "Temporary filename collision; retry"; fsUploadTemporary_ = ""; return;
    }
    fsUploadFile_ = LittleFS.open(fsUploadTemporary_, FILE_WRITE);
    if (!fsUploadFile_) { fsUploadStatus_ = 507; fsUploadError_ = "Cannot open temporary file; check free space"; }
    Serial.printf("[fs-upload] start: %s\n", fsUploadPath_.c_str());
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    fsUploadBytes_ += upload.currentSize;
    if (!fsUploadError_.isEmpty()) return;
    if (!fsUploadFile_ || fsUploadFile_.write(upload.buf, upload.currentSize) != upload.currentSize) {
      fsUploadStatus_ = 507; fsUploadError_ = "Write failed; check free filesystem space";
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (fsUploadFile_) { fsUploadFile_.flush(); fsUploadFile_.close(); }
    if (fsUploadError_.isEmpty()) {
      File check = LittleFS.open(fsUploadTemporary_, FILE_READ);
      if (!check || check.size() != fsUploadBytes_ || upload.totalSize != fsUploadBytes_) {
        fsUploadStatus_ = 500; fsUploadError_ = "Uploaded size does not match received file";
      }
      if (check) check.close();
    }
    fsUploadComplete_ = fsUploadError_.isEmpty();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (fsUploadFile_) fsUploadFile_.close();
    if (!fsUploadTemporary_.isEmpty()) LittleFS.remove(fsUploadTemporary_);
    fsUploadError_ = "Upload connection was interrupted"; fsUploadStatus_ = 400;
    fsUploadStarted_ = fsUploadComplete_ = false;
    Serial.println("[fs-upload] aborted; original file preserved");
  }
}

void RadioWebServer::fsUploadFinished() {
  if (!fsUploadStarted_ || !fsUploadComplete_) {
    if (!fsUploadStarted_) fsUploadStatus_ = 400;
    if (fsUploadError_.isEmpty()) fsUploadError_ = "No complete file received; use multipart/form-data";
  } else if (fsUploadError_.isEmpty() && !LittleFS.rename(fsUploadTemporary_, fsUploadPath_)) {
    fsUploadStatus_ = 500; fsUploadError_ = "Cannot commit uploaded file";
  }
  const bool ok = fsUploadError_.isEmpty();
  if (!ok && !fsUploadTemporary_.isEmpty()) LittleFS.remove(fsUploadTemporary_);
  if (ok && fsUploadPath_ == "/stations.txt") radio_.reloadStations();
  Serial.printf("[fs-upload] %s: %s (%u bytes)%s%s\n", ok ? "OK" : "FAILED", fsUploadPath_.c_str(),
                static_cast<unsigned>(fsUploadBytes_), ok ? "" : " ", fsUploadError_.c_str());
  server_.send(ok ? 200 : fsUploadStatus_, kJson, ok ?
      String("{\"ok\":true,\"path\":\"") + jsonEscape(fsUploadPath_) + "\",\"size\":" + String(fsUploadBytes_) + "}" :
      String("{\"ok\":false,\"error\":\"") + jsonEscape(fsUploadError_) + "\"}");
  fsUploadStarted_ = fsUploadComplete_ = false;
  fsUploadPath_ = ""; fsUploadTemporary_ = ""; fsUploadError_ = ""; fsUploadBytes_ = 0;
}

void RadioWebServer::fsDelete() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  String path;
  if (!normalizeFsPath(argument("path"), path)) {
    server_.send(400, kJson,
                 "{\"ok\":false,\"error\":\"invalid path\"}");
    return;
  }
  File file = LittleFS.open(path, FILE_READ);
  if (!file) {
    if (file) file.close();
    server_.send(404, kJson,
                 "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  const bool isDirectory = file.isDirectory();
  file.close();
  const bool ok = isDirectory ? removeRecursive(path) : LittleFS.remove(path);
  if (ok && path == "/stations.txt") radio_.reloadStations();
  server_.send(ok ? 200 : 500, kJson,
               ok ? "{\"ok\":true}"
                  : "{\"ok\":false,\"error\":\"delete failed\"}");
}

void RadioWebServer::fsMkdir() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  String path;
  if (!normalizeFsPath(argument("path"), path, true)) {
    server_.send(400, kJson,
                 "{\"ok\":false,\"error\":\"invalid path\"}");
    return;
  }
  const bool ok =
      path == "/" || LittleFS.exists(path) ||
      (ensureParentDirectories(path) && LittleFS.mkdir(path));
  server_.send(ok ? 200 : 500, kJson,
               ok ? "{\"ok\":true}"
                  : "{\"ok\":false,\"error\":\"mkdir failed\"}");
}

void RadioWebServer::fsRmdir() {
  if (!radio_.enterFsMaintenance()) {
    server_.send(503, kJson,
                 "{\"ok\":false,\"error\":\"filesystem busy\"}");
    return;
  }
  String path;
  if (!normalizeFsPath(argument("path"), path)) {
    server_.send(400, kJson,
                 "{\"ok\":false,\"error\":\"invalid path\"}");
    return;
  }
  File file = LittleFS.open(path, FILE_READ);
  if (!file || !file.isDirectory()) {
    if (file) file.close();
    server_.send(404, kJson,
                 "{\"ok\":false,\"error\":\"not found\"}");
    return;
  }
  file.close();
  const bool ok = removeRecursive(path);
  server_.send(ok ? 200 : 500, kJson,
               ok ? "{\"ok\":true}"
                  : "{\"ok\":false,\"error\":\"rmdir failed\"}");
}

void RadioWebServer::fsReboot() {
  server_.send(200, kJson, "{\"ok\":true,\"msg\":\"rebooting\"}");
  restartPending_ = true;
  restartAt_ = millis() + 600;
}

void RadioWebServer::addStation() {
  const String body = server_.arg("plain");
  Station station;
  station.name = argument("name");
  station.url = argument("url");
  station.logoName = normalizeLogo(argument("logo"));
  station.homepage = argument("homepage");
  if (station.name.isEmpty() && !body.isEmpty()) {
    station.name = jsonStringField(body, "name");
    station.url = jsonStringField(body, "url");
    station.logoName = normalizeLogo(jsonStringField(body, "logo"));
    station.homepage = jsonStringField(body, "homepage");
  }
  const bool ok = radio_.stations().add(station);
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::updateStation() {
  const int index = argument("index").toInt();
  const Station* old = radio_.stations().get(index);
  if (!old) {
    server_.send(404, kJson, "{\"ok\":false}");
    return;
  }
  Station station = *old;
  if (!argument("name").isEmpty()) station.name = argument("name");
  if (!argument("url").isEmpty()) station.url = argument("url");
  if (server_.hasArg("logo"))
    station.logoName = normalizeLogo(argument("logo"));
  if (server_.hasArg("homepage"))
    station.homepage = argument("homepage");
  server_.send(radio_.stations().update(index, station) ? 200 : 400, kJson,
               "{\"ok\":true}");
}

void RadioWebServer::deleteStation() {
  const int index = argument("index").toInt();
  const bool ok = radio_.stations().remove(index);
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::moveStation() {
  const String body = server_.arg("plain");
  int from = argument("from").toInt();
  int to = argument("to").toInt();
  if (!body.isEmpty()) {
    from = jsonIntField(body, "oldIndex", from);
    to = jsonIntField(body, "newIndex", to);
  }
  server_.send(radio_.stations().move(from, to) ? 200 : 400, kJson,
               "{\"ok\":true}");
}

void RadioWebServer::selectPresetBank() {
  const int bank = argument("bank").toInt();
  const bool ok = bank >= 0 && bank < PresetStore::kBankCount &&
                  radio_.selectPresetBank(static_cast<uint8_t>(bank));
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::savePreset() {
  const int slot = argument("slot").toInt();
  const bool ok = slot >= 0 && slot < PresetStore::kSlotCount &&
                  radio_.saveCurrentStationPreset(static_cast<uint8_t>(slot));
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::deletePreset() {
  const int slot = argument("slot").toInt();
  const bool ok = slot >= 0 && slot < PresetStore::kSlotCount &&
                  radio_.clearPreset(static_cast<uint8_t>(slot));
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::playPreset() {
  const int slot = argument("slot").toInt();
  const bool ok = slot >= 0 && slot < PresetStore::kSlotCount &&
                  radio_.playPreset(static_cast<uint8_t>(slot));
  server_.send(ok ? 200 : 400, kJson, ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

void RadioWebServer::backgroundUploadFinished() {
  if (backgroundUploadFile_) backgroundUploadFile_.close();
  const bool ok = !backgroundUploadFailed_ && !backgroundUploadPath_.isEmpty();
  if (!ok && !backgroundUploadPath_.isEmpty()) {
    LittleFS.remove(backgroundUploadPath_);
  }
  if (ok) {
    Serial.printf("[bg-upload] kesz: %s (%u byte)\n",
                  backgroundUploadPath_.c_str(),
                  static_cast<unsigned>(backgroundUploadBytes_));
  } else {
    Serial.printf("[bg-upload] hiba: %s\n", backgroundUploadError_.c_str());
  }
  server_.send(ok ? 200 : 400, kJson,
               ok ? "{\"ok\":true,\"path\":\"" +
                        jsonEscape(backgroundUploadPath_) + "\"}"
                  : "{\"ok\":false,\"error\":\"" +
                        jsonEscape(backgroundUploadError_.isEmpty()
                                       ? String("background upload failed")
                                       : backgroundUploadError_) +
                        "\"}");
  backgroundUploadFinalizePending_ = true;
  backgroundUploadPath_ = "";
  backgroundUploadError_ = "";
  backgroundUploadBytes_ = 0;
  backgroundUploadFailed_ = false;
}

void RadioWebServer::backgroundUploadChunk() {
  constexpr size_t kMaximumBackgroundUpload = 480 * 320 * 2 + 8 + 4096;
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (backgroundUploadFile_) {
      backgroundUploadFile_.close();
    }
    backgroundUploadFailed_ = false;
    backgroundUploadError_ = "";
    backgroundUploadBytes_ = 0;
    backgroundUploadFinalizePending_ = false;
    backgroundUploadPath_ = "";
    radio_.beginBackgroundUploadMode();
    String filename = upload.filename;
    filename.replace('\\', '-');
    filename.replace('/', '-');
    if (filename.isEmpty()) filename = "background.sr565";
    if (!filename.endsWith(".sr565")) filename += ".sr565";
    if (!LittleFS.exists("/backgrounds")) LittleFS.mkdir("/backgrounds");
    backgroundUploadPath_ = "/backgrounds/" + filename;
    Serial.printf("[bg-upload] start: %s\n", backgroundUploadPath_.c_str());
    if (LittleFS.exists(backgroundUploadPath_))
      LittleFS.remove(backgroundUploadPath_);
    backgroundUploadFile_ = LittleFS.open(backgroundUploadPath_, FILE_WRITE);
    backgroundUploadFailed_ = !backgroundUploadFile_;
    if (backgroundUploadFailed_) {
      backgroundUploadError_ = Language::text("Nem sikerült megnyitni a célfájlt.");
    }
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    backgroundUploadBytes_ += upload.currentSize;
    if (backgroundUploadBytes_ > kMaximumBackgroundUpload) {
      backgroundUploadFailed_ = true;
      backgroundUploadError_ = Language::text("A háttérfájl túl nagy.");
    } else if (!backgroundUploadFile_) {
      backgroundUploadFailed_ = true;
      backgroundUploadError_ = Language::text("A célfájl nem elérhető íráshoz.");
    } else if (backgroundUploadFile_.write(upload.buf, upload.currentSize) !=
               upload.currentSize) {
      backgroundUploadFailed_ = true;
      backgroundUploadError_ = Language::text("Írási hiba a háttérfájl mentése közben.");
    }
  } else if (upload.status == UPLOAD_FILE_END ||
             upload.status == UPLOAD_FILE_ABORTED) {
    if (backgroundUploadFile_) backgroundUploadFile_.close();
    if (upload.status == UPLOAD_FILE_ABORTED) {
      backgroundUploadFailed_ = true;
      if (backgroundUploadError_.isEmpty()) {
        backgroundUploadError_ = Language::text("A feltöltési kapcsolat megszakadt.");
      }
      if (!backgroundUploadPath_.isEmpty() && LittleFS.exists(backgroundUploadPath_)) {
        LittleFS.remove(backgroundUploadPath_);
      }
    }
  }
}

void RadioWebServer::logoUploadFinished() {
  if (logoUploadFile_) logoUploadFile_.close();
  if (logoUploadFailed_ || logoUploadPath_.isEmpty()) {
    if (!logoUploadPath_.isEmpty()) LittleFS.remove(logoUploadPath_);
    server_.send(400, kJson,
                 String("{\"ok\":false,\"error\":\"") +
                     jsonEscape(Language::text("Hibás logófájl.")) + "\"}");
  } else {
    server_.send(200, kJson,
                 "{\"ok\":true,\"path\":\"" +
                     jsonEscape(logoUploadPath_) + "\"}");
  }
  logoUploadPath_ = "";
  logoUploadBytes_ = 0;
  logoUploadFailed_ = false;
}

void RadioWebServer::logoUploadChunk() {
  constexpr size_t kMaximumLogoUpload = 160 * 1024;
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    logoUploadFailed_ = false;
    logoUploadBytes_ = 0;
    String filename = safeLogoFilename(upload.filename);
    if (filename.isEmpty()) filename = "radio-browser.png";
    if (!filename.endsWith(".png")) filename += ".png";
    if (!LittleFS.exists("/logos")) LittleFS.mkdir("/logos");
    logoUploadPath_ = "/logos/" + filename;
    if (LittleFS.exists(logoUploadPath_)) LittleFS.remove(logoUploadPath_);
    logoUploadFile_ = LittleFS.open(logoUploadPath_, FILE_WRITE);
    logoUploadFailed_ = !logoUploadFile_;
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    logoUploadBytes_ += upload.currentSize;
    if (logoUploadBytes_ > kMaximumLogoUpload || !logoUploadFile_ ||
        logoUploadFile_.write(upload.buf, upload.currentSize) !=
            upload.currentSize) {
      logoUploadFailed_ = true;
    }
  } else if (upload.status == UPLOAD_FILE_END ||
             upload.status == UPLOAD_FILE_ABORTED) {
    if (logoUploadFile_) logoUploadFile_.close();
    if (upload.status == UPLOAD_FILE_ABORTED) logoUploadFailed_ = true;
  }
}

void RadioWebServer::artworkCacheFinished() {
  if (artworkUploadFile_) artworkUploadFile_.close();
  bool queued = false;
  if (!artworkUploadFailed_ && !artworkUploadPath_.isEmpty() &&
      !artworkUploadUrl_.isEmpty()) {
    queued =
        radio_.logos().queueBrowserPng(artworkUploadUrl_, artworkUploadPath_);
  }
  if (!queued) {
    if (!artworkUploadPath_.isEmpty()) LittleFS.remove(artworkUploadPath_);
    server_.send(503, kJson,
                 String("{\"ok\":false,\"error\":\"") +
                     jsonEscape(Language::text("A logófeldolgozó foglalt.")) + "\"}");
  } else {
    server_.send(202, kJson, "{\"ok\":true}");
  }
  artworkUploadPath_ = "";
  artworkUploadUrl_ = "";
  artworkUploadBytes_ = 0;
  artworkUploadFailed_ = false;
}

void RadioWebServer::artworkCacheChunk() {
  constexpr size_t kMaximumBrowserArtwork = 240 * 1024;
  HTTPUpload& upload = server_.upload();
  if (upload.status == UPLOAD_FILE_START) {
    purgeCacheForSpace(kMaximumBrowserArtwork + 96 * 1024);
    artworkUploadFailed_ = false;
    artworkUploadBytes_ = 0;
    artworkUploadUrl_ = argument("url");
    Serial.printf("[web] artwork cache upload: %s\n",
                  artworkUploadUrl_.c_str());
    if (!LittleFS.exists("/cache")) LittleFS.mkdir("/cache");
    artworkUploadPath_ =
        "/cache/browser-" + String(static_cast<unsigned long>(esp_random()),
                                   HEX) +
        ".png";
    artworkUploadFile_ = LittleFS.open(artworkUploadPath_, FILE_WRITE);
    artworkUploadFailed_ =
        !artworkUploadFile_ ||
        (!artworkUploadUrl_.startsWith("http://") &&
         !artworkUploadUrl_.startsWith("https://"));
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    artworkUploadBytes_ += upload.currentSize;
    if (artworkUploadBytes_ > kMaximumBrowserArtwork ||
        !artworkUploadFile_ ||
        artworkUploadFile_.write(upload.buf, upload.currentSize) !=
            upload.currentSize) {
      artworkUploadFailed_ = true;
    }
  } else if (upload.status == UPLOAD_FILE_END ||
             upload.status == UPLOAD_FILE_ABORTED) {
    if (artworkUploadFile_) artworkUploadFile_.close();
    if (upload.status == UPLOAD_FILE_ABORTED) artworkUploadFailed_ = true;
  }
}

void RadioWebServer::artworkProxy() {
  const String url = argument("url");
  if (!url.startsWith("http://") && !url.startsWith("https://")) {
    server_.send(400, kJson, "{\"ok\":false,\"error\":\"bad url\"}");
    return;
  }

  HTTPClient http;
  NetworkClient plainClient;
  NetworkClientSecure secureClient;
  NetworkClient* client = &plainClient;
  if (url.startsWith("https://")) {
    secureClient.setInsecure();
    client = &secureClient;
  }
  http.setConnectTimeout(4000);
  http.setTimeout(6000);
  http.setUserAgent("LVGL-Radio/1.0 ESP32");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(*client, url)) {
    server_.send(502, kJson, "{\"ok\":false,\"error\":\"begin failed\"}");
    return;
  }

  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    server_.send(502, kJson, "{\"ok\":false,\"error\":\"fetch failed\"}");
    return;
  }

  constexpr size_t kMaximumProxyArtwork = 240 * 1024;
  const int declaredLength = http.getSize();
  if (declaredLength > 0 &&
      static_cast<size_t>(declaredLength) > kMaximumProxyArtwork) {
    http.end();
    server_.send(413, kJson, "{\"ok\":false,\"error\":\"too large\"}");
    return;
  }

  server_.sendHeader("Cache-Control", "no-store");
  server_.setContentLength(declaredLength > 0
                               ? static_cast<size_t>(declaredLength)
                               : CONTENT_LENGTH_UNKNOWN);
  server_.send(200, contentTypeFor(url), "");

  WiFiClient output = server_.client();
  NetworkClient* input = http.getStreamPtr();
  uint8_t buffer[1024];
  size_t written = 0;
  uint32_t lastDataAt = millis();
  while (output.connected() &&
         (http.connected() || input->available()) &&
         written < kMaximumProxyArtwork) {
    const size_t available = input->available();
    if (!available) {
      if (millis() - lastDataAt > 5000) break;
      delay(1);
      continue;
    }
    const size_t requested =
        min(min(available, sizeof(buffer)), kMaximumProxyArtwork - written);
    const int received = input->readBytes(buffer, requested);
    if (received <= 0) break;
    if (output.write(buffer, received) != static_cast<size_t>(received)) break;
    written += received;
    lastDataAt = millis();
    delay(0);
  }
  http.end();
  Serial.printf("[web] artwork proxy: %u byte, %s\n",
                static_cast<unsigned>(written), url.c_str());
}

void RadioWebServer::notFound() {
  String path = server_.uri();
  if (path.indexOf("..") >= 0) {
    server_.send(400, "text/plain", Language::text("Hibás útvonal."));
    return;
  }
  if (LittleFS.exists(path)) {
    serveFile(path, contentTypeFor(path));
  } else if (radio_.wifi().accessPointMode()) {
    server_.sendHeader("Location", "http://" + radio_.wifi().address() + "/",
                       true);
    server_.send(302, "text/plain", "");
  } else {
    server_.send(404, "text/plain; charset=utf-8", Language::text("Nincs ilyen oldal."));
  }
}

String RadioWebServer::argument(const String& name) const {
  return server_.hasArg(name) ? server_.arg(name) : String();
}

String RadioWebServer::jsonEscape(const String& value) {
  String escaped;
  escaped.reserve(value.length() + 8);
  for (const char character : value) {
    switch (character) {
      case '\\':
        escaped += "\\\\";
        break;
      case '"':
        escaped += "\\\"";
        break;
      case '\n':
        escaped += "\\n";
        break;
      case '\r':
        escaped += "\\r";
        break;
      case '\t':
        escaped += "\\t";
        break;
      default:
        if (static_cast<uint8_t>(character) >= 0x20) escaped += character;
    }
  }
  return escaped;
}

String RadioWebServer::jsonStringField(const String& body,
                                       const String& name) {
  const String key = "\"" + name + "\"";
  int start = body.indexOf(key);
  if (start < 0) return "";
  start = body.indexOf(':', start + key.length());
  start = body.indexOf('"', start + 1);
  if (start < 0) return "";
  ++start;
  String value;
  bool escaped = false;
  for (int index = start; index < static_cast<int>(body.length()); ++index) {
    const char character = body[index];
    if (escaped) {
      value += character;
      escaped = false;
    } else if (character == '\\') {
      escaped = true;
    } else if (character == '"') {
      break;
    } else {
      value += character;
    }
  }
  return value;
}

int RadioWebServer::jsonIntField(const String& body, const String& name,
                                 int fallback) {
  const String key = "\"" + name + "\"";
  int start = body.indexOf(key);
  if (start < 0) return fallback;
  start = body.indexOf(':', start + key.length());
  if (start < 0) return fallback;
  return body.substring(start + 1).toInt();
}

String RadioWebServer::contentTypeFor(const String& path) {
  if (path.endsWith(".html")) return "text/html; charset=utf-8";
  if (path.endsWith(".css")) return "text/css; charset=utf-8";
  if (path.endsWith(".js")) return "application/javascript; charset=utf-8";
  if (path.endsWith(".png")) return "image/png";
  if (path.endsWith(".jpg") || path.endsWith(".jpeg")) return "image/jpeg";
  if (path.endsWith(".webp")) return "image/webp";
  if (path.endsWith(".svg")) return "image/svg+xml";
  if (path.endsWith(".webmanifest")) return "application/manifest+json";
  if (path.endsWith(".json")) return kJson;
  return "application/octet-stream";
}

bool RadioWebServer::normalizeFsPath(String input, String& output,
                                     bool allowRoot) {
  input.trim();
  input.replace('\\', '/');
  if (input.isEmpty()) return false;
  if (!input.startsWith("/")) input = "/" + input;
  while (input.indexOf("//") >= 0) input.replace("//", "/");
  while (input.endsWith("/") && input.length() > 1)
    input.remove(input.length() - 1);
  if (input.length() > 255) return false;

  int start = 1;
  while (start <= static_cast<int>(input.length())) {
    int end = input.indexOf('/', start);
    if (end < 0) end = input.length();
    const String part = input.substring(start, end);
    if (part == "." || part == "..") return false;
    for (size_t index = 0; index < part.length(); ++index) {
      if (static_cast<uint8_t>(part[index]) < 0x20) return false;
    }
    start = end + 1;
  }
  if (!allowRoot && input == "/") return false;
  output = input;
  return true;
}

bool RadioWebServer::ensureParentDirectories(const String& path) {
  const int lastSlash = path.lastIndexOf('/');
  if (lastSlash <= 0) return true;
  const String parent = path.substring(0, lastSlash);
  String current;
  int start = 1;
  while (start <= static_cast<int>(parent.length())) {
    int end = parent.indexOf('/', start);
    if (end < 0) end = parent.length();
    const String part = parent.substring(start, end);
    if (!part.isEmpty()) {
      current += "/" + part;
      if (!LittleFS.exists(current) && !LittleFS.mkdir(current))
        return false;
    }
    start = end + 1;
  }
  return true;
}

String RadioWebServer::safeLogoFilename(String filename) {
  filename.replace('\\', '-');
  filename.replace('/', '-');
  String safe;
  safe.reserve(min<size_t>(filename.length(), 64));
  for (size_t index = 0; index < filename.length() && safe.length() < 64;
       ++index) {
    const char character = filename[index];
    if (isalnum(static_cast<unsigned char>(character)) ||
        character == '-' || character == '_' || character == '.') {
      safe += character;
    }
  }
  if (safe == "." || safe == "..") safe = "";
  return safe;
}
