#pragma once

#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/button/button.h"
#include "esphome/components/esp32_ble_server/ble_characteristic.h"
#include "esphome/components/esp32_ble_server/ble_server.h"
#include "esphome/core/component.h"
#include "esphome/core/preferences.h"

namespace esphome::telly_ble_remote {

constexpr uint32_t KEY_TAP_MS = 80;

class TellyBleRemote : public Component {
 public:
  TellyBleRemote(esp32_ble_server::BLEServer *server, esp32_ble_server::BLECharacteristic *report,
                 esp32_ble_server::BLEDescriptor *subscription, binary_sensor::BinarySensor *ready)
      : server_(server), report_(report), subscription_(subscription), ready_(ready) {}

  void setup() override;
  void loop() override;
  float get_setup_priority() const override { return setup_priority::AFTER_BLUETOOTH + 11.0f; }

  void pair();
  void press_key(uint16_t usage, uint32_t hold_ms = KEY_TAP_MS);
  void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
  void gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t interface, esp_ble_gatts_cb_param_t *param);
  void ble_before_disabled_event_handler();

 protected:
  enum class Advertising { IDLE, CONFIGURING, STARTING, ACTIVE, STOPPING };
  struct SavedSubscription {
    esp_bd_addr_t peer{};
    uint8_t enabled{0};
  };

  bool wants_advertising_() const;
  void update_advertising_();
  void advertising_failed_(Advertising fallback = Advertising::IDLE);
  void close_pairing_();
  void on_connect_(const esp_ble_gatts_cb_param_t::gatts_connect_evt_param &connection);
  void on_disconnect_();
  bool is_bonded_(const uint8_t *peer) const;
  void save_subscription_();
  void update_ready_();
  bool send_report_(uint16_t usage);
  void release_key_(uint8_t retries);

  esp32_ble_server::BLEServer *server_;
  esp32_ble_server::BLECharacteristic *report_;
  esp32_ble_server::BLEDescriptor *subscription_;
  binary_sensor::BinarySensor *ready_;

  Advertising advertising_{Advertising::IDLE};
  uint8_t advertising_pending_{0};
  bool advertising_retry_pending_{false};
  bool hid_service_ready_{false};
  bool has_bond_{false};
  bool pairing_open_{false};
  bool confirmation_pending_{false};
  bool connected_{false};
  bool peer_was_bonded_{false};
  bool authenticated_{false};
  bool subscribed_{false};
  bool key_pressed_{false};

  uint16_t report_handle_{0};
  uint16_t connection_id_{0};
  esp_bd_addr_t peer_{};
  ESPPreferenceObject subscription_preference_;
  SavedSubscription saved_subscription_{};
};

class TellyPairButton : public button::Button {
 public:
  void set_remote(TellyBleRemote *remote) { this->remote_ = remote; }

 protected:
  void press_action() override { this->remote_->pair(); }
  TellyBleRemote *remote_{nullptr};
};

class TellyCommandButton : public button::Button {
 public:
  TellyCommandButton(TellyBleRemote *remote, uint16_t usage, uint32_t hold_ms = KEY_TAP_MS)
      : remote_(remote), usage_(usage), hold_ms_(hold_ms) {}

 protected:
  void press_action() override { this->remote_->press_key(this->usage_, this->hold_ms_); }
  TellyBleRemote *remote_;
  uint16_t usage_;
  uint32_t hold_ms_;
};

}  // namespace esphome::telly_ble_remote
