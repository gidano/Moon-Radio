#pragma once

#include <FS.h>
#include <WiFi.h>
#include <array>
#include <vector>

class WifiManager {
 public:
  explicit WifiManager(fs::FS& filesystem);

  bool begin();
  // Indításkor a blokkoló Wi-Fi várakozás alatt hívódik (~20-100 ms-onként),
  // hogy a kijelző (bootlogó lejárta, LVGL) közben is kiszolgálható legyen.
  void setWaitHook(void (*hook)(void*), void* context) {
    waitHook_ = hook;
    waitContext_ = context;
  }
  void loop();
  static constexpr size_t kMaxNetworks = 5;
  struct Network {
    String ssid;
    String password;
  };
  struct NetworkEdit {
    String ssid;
    String password;
    String originalSsid;
    bool keepPassword{false};
  };
  bool saveCredentials(const String& ssid, const String& password);
  bool savedNetworks(std::vector<Network>& networks);
  bool saveNetworks(const std::array<NetworkEdit, kMaxNetworks>& edits);

  bool connected() const;
  bool accessPointMode() const;
  String address() const;
  String ssid() const;
  int rssi() const;

 private:
  using Credential = Network;

  bool loadCredentials();
  bool writeCredentials(const std::vector<Credential>& credentials);
  bool findAccessPoint(const String& ssid, std::array<uint8_t, 6>& bssid,
                       int32_t& channel);
  bool tryConnect(const Credential& credential, uint32_t timeoutMs);
  void startAccessPoint();
  void waitStep(uint32_t ms);

  fs::FS& filesystem_;
  std::vector<Credential> credentials_;
  bool accessPointMode_{false};
  uint32_t lastReconnectAttempt_{0};
  size_t reconnectIndex_{0};
  uint32_t disconnectedSince_{0};
  mutable bool hasSmoothedRssi_{false};
  mutable int smoothedRssi_{-70};
  void (*waitHook_)(void*){nullptr};
  void* waitContext_{nullptr};
};
