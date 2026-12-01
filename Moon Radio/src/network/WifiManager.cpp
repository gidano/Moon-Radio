#include "WifiManager.h"

#include <Arduino.h>

namespace {

constexpr const char* kCredentialsPath = "/wifi.txt";
constexpr const char* kCredentialsTempPath = "/wifi.txt.tmp";
constexpr const char* kHostname = "lvgl-radio";
constexpr const char* kAccessPointName = "Moon-Radio-Setup";
constexpr int32_t kRssiDisconnected = -100;
constexpr uint32_t kInitialConnectTimeoutMs = 15000;
constexpr uint32_t kReconnectTimeoutMs = 8000;
constexpr uint32_t kReconnectIntervalMs = 15000;
constexpr uint32_t kRuntimeApFallbackMs = 5UL * 60UL * 1000UL;

bool wifiDriverStarted() {
  return WiFi.getMode() != WIFI_MODE_NULL;
}

void safeStaDisconnect(bool wifioff = false, bool eraseap = false) {
  if (wifiDriverStarted()) WiFi.disconnect(wifioff, eraseap);
}

void safeSoftApDisconnect(bool wifioff = false) {
  const wifi_mode_t mode = WiFi.getMode();
  if (mode == WIFI_AP || mode == WIFI_AP_STA) WiFi.softAPdisconnect(wifioff);
}

bool readNonEmptyLine(File& file, String& result) {
  while (file.available()) {
    result = file.readStringUntil('\n');
    if (result.endsWith("\r")) result.remove(result.length() - 1);
    if (!result.isEmpty()) return true;
  }
  result = "";
  return false;
}

}  // namespace

WifiManager::WifiManager(fs::FS& filesystem) : filesystem_(filesystem) {
  credentials_.reserve(kMaxNetworks);
}

bool WifiManager::findAccessPoint(const String& ssid,
                                  std::array<uint8_t, 6>& bssid,
                                  int32_t& channel) {
  channel = 0;
  // Aszinkron szkennelés: a ~2,6 s alatt a kijelző is kiszolgálható.
  int networkCount = WiFi.scanNetworks(true, true, false, 200, 0U);
  const uint32_t scanStarted = millis();
  while (networkCount == WIFI_SCAN_RUNNING && millis() - scanStarted < 6000) {
    waitStep(20);
    networkCount = WiFi.scanComplete();
  }
  if (networkCount <= 0) {
    WiFi.scanDelete();
    return false;
  }

  int strongestIndex = -1;
  int strongestRssi = -1000;
  for (int i = 0; i < networkCount; ++i) {
    if (WiFi.SSID(i) != ssid) continue;
    const int candidateRssi = WiFi.RSSI(i);
    if (strongestIndex < 0 || candidateRssi > strongestRssi) {
      strongestIndex = i;
      strongestRssi = candidateRssi;
    }
  }

  if (strongestIndex < 0) {
    WiFi.scanDelete();
    return false;
  }

  bssid.fill(0);
  const uint8_t* sourceBssid = WiFi.BSSID(strongestIndex);
  if (sourceBssid != nullptr) {
    memcpy(bssid.data(), sourceBssid, bssid.size());
  }
  channel = WiFi.channel(strongestIndex);
  WiFi.scanDelete();
  return channel > 0;
}

bool WifiManager::savedNetworks(std::vector<Network>& networks) {
  networks.clear();
  File file = filesystem_.open(kCredentialsPath, FILE_READ);
  if (!file) return !filesystem_.exists(kCredentialsPath);
  while (file.available()) {
    String ssid;
    if (!readNonEmptyLine(file, ssid)) break;
    String password = file.readStringUntil('\n');
    if (password.endsWith("\r")) password.remove(password.length() - 1);
    networks.push_back({ssid, password});
  }
  file.close();
  return true;
}

bool WifiManager::loadCredentials() {
  if (!savedNetworks(credentials_)) return false;
  return !credentials_.empty();
}

bool WifiManager::writeCredentials(const std::vector<Credential>& credentials) {
  File file = filesystem_.open(kCredentialsTempPath, FILE_WRITE);
  if (!file) return false;
  bool ok = true;
  for (const auto& network : credentials) {
    if (file.print(network.ssid) != network.ssid.length() || file.print("\n") != 1 ||
        file.print(network.password) != network.password.length() || file.print("\n") != 1) {
      ok = false;
      break;
    }
  }
  file.flush();
  if (file.getWriteError()) ok = false;
  file.close();
  if (!ok || !filesystem_.rename(kCredentialsTempPath, kCredentialsPath)) {
    filesystem_.remove(kCredentialsTempPath);
    return false;
  }
  return true;
}

bool WifiManager::saveNetworks(const std::array<NetworkEdit, kMaxNetworks>& edits) {
  std::vector<Network> oldNetworks;
  if (!savedNetworks(oldNetworks) || oldNetworks.size() > kMaxNetworks) return false;
  std::vector<Credential> updated;
  updated.reserve(kMaxNetworks);
  for (size_t i = 0; i < edits.size(); ++i) {
    const auto& edit = edits[i];
    if (edit.ssid.isEmpty()) {
      if (i == 0 || !edit.password.isEmpty() || edit.keepPassword) return false;
      continue;
    }
    if (edit.ssid.length() > 32 || edit.ssid.indexOf('\r') >= 0 || edit.ssid.indexOf('\n') >= 0 ||
        edit.password.indexOf('\r') >= 0 || edit.password.indexOf('\n') >= 0) return false;
    String password = edit.password;
    if (edit.keepPassword) {
      if (!password.isEmpty() || i >= oldNetworks.size() || oldNetworks[i].ssid != edit.originalSsid ||
          edit.ssid != edit.originalSsid) return false;
      password = oldNetworks[i].password;
    }
    if (password.length() > 64) return false;
    if (password.length() == 64) {
      for (size_t j = 0; j < password.length(); ++j)
        if (!isxdigit(static_cast<unsigned char>(password[j]))) return false;
    }
    updated.push_back({edit.ssid, password});
  }
  return !updated.empty() && writeCredentials(updated);
}

bool WifiManager::tryConnect(const Credential& credential,
                             uint32_t timeoutMs) {
  const bool keepAccessPoint = accessPointMode_;
  if (!keepAccessPoint) {
    safeSoftApDisconnect(true);
  }
  safeStaDisconnect(false, false);
  WiFi.mode(keepAccessPoint ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.setHostname(kHostname);

  std::array<uint8_t, 6> bssid{};
  int32_t channel = 0;
  if (findAccessPoint(credential.ssid, bssid, channel)) {
    WiFi.begin(credential.ssid.c_str(), credential.password.c_str(), channel,
               bssid.data(), true);
    Serial.printf("[wifi] Kapcsolodas celzott AP-hoz: %s, ch=%ld\n",
                  credential.ssid.c_str(), static_cast<long>(channel));
  } else {
    WiFi.begin(credential.ssid.c_str(), credential.password.c_str());
    Serial.printf("[wifi] Kapcsolodas AP-szken nelkul: %s\n",
                  credential.ssid.c_str());
  }
  Serial.printf("[wifi] Kapcsolodas: %s\n", credential.ssid.c_str());

  const uint32_t started = millis();
  while (millis() - started < timeoutMs) {
    if (WiFi.status() == WL_CONNECTED &&
        WiFi.localIP() != IPAddress(static_cast<uint32_t>(0))) {
      WiFi.setSleep(false);
      WiFi.setAutoReconnect(true);
      if (keepAccessPoint) {
        safeSoftApDisconnect(true);
        WiFi.mode(WIFI_STA);
      }
      accessPointMode_ = false;
      disconnectedSince_ = 0;
      hasSmoothedRssi_ = false;
      Serial.printf("[wifi] IP: %s\n", WiFi.localIP().toString().c_str());
      return true;
    }
    waitStep(100);
  }
  safeStaDisconnect();
  if (keepAccessPoint) {
    WiFi.mode(WIFI_AP_STA);
    if (WiFi.softAPIP() == IPAddress(static_cast<uint32_t>(0))) {
      WiFi.softAP(kAccessPointName);
    }
    accessPointMode_ = true;
  }
  return false;
}

void WifiManager::waitStep(uint32_t ms) {
  if (waitHook_) waitHook_(waitContext_);
  delay(ms);
}

void WifiManager::startAccessPoint() {
  safeStaDisconnect(true, false);
  WiFi.mode(credentials_.empty() ? WIFI_AP : WIFI_AP_STA);
  WiFi.softAP(kAccessPointName);
  accessPointMode_ = true;
  Serial.printf("[wifi] Beallito AP: %s, IP: %s\n", kAccessPointName,
                WiFi.softAPIP().toString().c_str());
}

bool WifiManager::begin() {
  WiFi.persistent(false);
  WiFi.useStaticBuffers(true);
  WiFi.mode(WIFI_MODE_NULL);
  WiFi.setHostname(kHostname);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  loadCredentials();
  if (credentials_.empty()) {
    startAccessPoint();
    return false;
  }
  for (const Credential& credential : credentials_) {
    if (tryConnect(credential, kInitialConnectTimeoutMs)) return true;
  }
  startAccessPoint();
  return false;
}

void WifiManager::loop() {
  if (credentials_.empty()) {
    return;
  }

  const uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED) {
    disconnectedSince_ = 0;
    if (accessPointMode_) {
      safeSoftApDisconnect(true);
      WiFi.mode(WIFI_STA);
      accessPointMode_ = false;
    }
    return;
  }

  if (disconnectedSince_ == 0) {
    disconnectedSince_ = now;
    Serial.println("[wifi] Kapcsolat megszakadt, ujracsatlakozas varakozassal");
  }

  if (now - lastReconnectAttempt_ < kReconnectIntervalMs) return;
  lastReconnectAttempt_ = now;
  if (reconnectIndex_ >= credentials_.size()) reconnectIndex_ = 0;
  const bool connectedNow = tryConnect(credentials_[reconnectIndex_], kReconnectTimeoutMs);
  reconnectIndex_ = connectedNow ? 0 : (reconnectIndex_ + 1) % credentials_.size();

  if (!connectedNow && !accessPointMode_ &&
      millis() - disconnectedSince_ >= kRuntimeApFallbackMs) {
    Serial.println("[wifi] Tartosan nincs kapcsolat, beallito AP inditasa");
    startAccessPoint();
  }
}

bool WifiManager::saveCredentials(const String& inputSsid,
                                  const String& inputPassword) {
  String ssid = inputSsid;
  ssid.trim();
  if (ssid.isEmpty() || ssid.length() > 32 || ssid.indexOf('\r') >= 0 ||
      ssid.indexOf('\n') >= 0 || inputPassword.indexOf('\r') >= 0 ||
      inputPassword.indexOf('\n') >= 0 || inputPassword.length() > 64) return false;
  std::vector<Network> networks;
  if (!savedNetworks(networks)) return false;
  if (networks.empty()) networks.push_back({ssid, inputPassword});
  else networks[0] = {ssid, inputPassword};
  return writeCredentials(networks);
}

bool WifiManager::connected() const {
  return WiFi.status() == WL_CONNECTED;
}

bool WifiManager::accessPointMode() const { return accessPointMode_; }

String WifiManager::address() const {
  return accessPointMode_ ? WiFi.softAPIP().toString()
                          : WiFi.localIP().toString();
}

String WifiManager::ssid() const {
  return accessPointMode_ ? String(kAccessPointName) : WiFi.SSID();
}

int WifiManager::rssi() const {
  if (!connected()) {
    hasSmoothedRssi_ = false;
    smoothedRssi_ = kRssiDisconnected;
    return kRssiDisconnected;
  }

  const int currentRssi = WiFi.RSSI();
  if (!hasSmoothedRssi_) {
    smoothedRssi_ = currentRssi;
    hasSmoothedRssi_ = true;
  } else {
    smoothedRssi_ = ((smoothedRssi_ * 3) + currentRssi) / 4;
  }
  return smoothedRssi_;
}
