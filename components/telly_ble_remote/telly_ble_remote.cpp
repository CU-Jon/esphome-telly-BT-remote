#include "telly_ble_remote.h"

#include <algorithm>
#include <cstring>
#include <esp_err.h>
#include <vector>

#include "esphome/components/esp32_ble_server/ble_service.h"
#include "esphome/core/log.h"

namespace esphome::telly_ble_remote {

namespace {
constexpr char TAG[] = "telly_ble_remote";
constexpr uint32_t PAIRING_WINDOW_MS = 60000;
constexpr uint32_t SUBSCRIPTION_KEY = 0x742D626C;
constexpr uint8_t WAIT_ADV_DATA = 1;
constexpr uint8_t WAIT_SCAN_RESPONSE = 2;

// The TYRC-1 advertises different manufacturer data in the two packets.
// Use the ESP32's own address so this is paired as a separate remote.
uint8_t advertisement[]{
    0x02, 0x01, 0x05,                         // Limited discoverable, LE only
    0x03, 0x03, 0x12, 0x18,                   // HID service
    0x06, 0x09, 'B', 'T', '3', '8', 'B',      // BT38B
    0x05, 0xFF, 0x5D, 0x00, 0x55, 0x66,
};
uint8_t scan_response[]{
    0x03, 0x03, 0x12, 0x18,
    0x03, 0x19, 0x80, 0x01,                   // Remote control appearance
    0x06, 0x09, 'B', 'T', '3', '8', 'B',
    0x05, 0xFF, 0x5D, 0x00, 0x55, 0x88,
};

bool same_peer(const uint8_t *left, const uint8_t *right) {
  return std::memcmp(left, right, sizeof(esp_bd_addr_t)) == 0;
}
}  // namespace

void TellyBleRemote::setup() {
  // The server still owns GATT and security. Only this component advertises.
  this->server_->set_advertising_required(false);
  this->server_->set_pairing_enabled(false);
  this->ready_->publish_initial_state(false);
  this->subscription_preference_ = global_preferences->make_preference<SavedSubscription>(SUBSCRIPTION_KEY);
  this->subscription_preference_.load(&this->saved_subscription_);
  // This replaces the server's in-memory CCCD callback. HID reports are sent
  // directly to the authenticated connection so a bond can restore its CCCD.
  this->subscription_->on_write([this](std::span<const uint8_t> value, uint16_t id) {
    if (!this->connected_ || id != this->connection_id_ || value.size() != 2)
      return;
    this->subscribed_ = value[0] == 0x01 && value[1] == 0x00;
    this->save_subscription_();
    this->update_ready_();
  });
}

void TellyBleRemote::loop() {
  if (this->hid_service_ready_ || !this->server_->is_running() || this->report_handle_ == 0)
    return;
  auto *service = this->report_->get_service();
  if (service == nullptr || !service->is_running())
    return;
  this->hid_service_ready_ = true;
  this->has_bond_ = esp_ble_get_bond_device_num() > 0;
  this->update_advertising_();
}

void TellyBleRemote::pair() {
  if (this->confirmation_pending_) {
    // The operator presses Pair again after comparing the numbers.
    if (esp_ble_confirm_reply(this->peer_, true) == ESP_OK)
      this->confirmation_pending_ = false;
    else
      ESP_LOGW(TAG, "Could not confirm the pairing request");
    return;
  }
  if (this->authenticated_) {
    ESP_LOGI(TAG, "The Telly is already connected");
    return;
  }
  this->pairing_open_ = true;
  this->server_->set_pairing_enabled(true);
  this->set_timeout("pairing", PAIRING_WINDOW_MS, [this]() { this->close_pairing_(); });
  ESP_LOGI(TAG, "Pairing open for %u seconds. Select Pair on the Telly.",
           static_cast<unsigned>(PAIRING_WINDOW_MS / 1000));
  if (!this->hid_service_ready_)
    ESP_LOGW(TAG, "Waiting for the BLE HID service (report handle %u)", static_cast<unsigned>(this->report_handle_));
  this->update_advertising_();
}

void TellyBleRemote::close_pairing_() {
  this->pairing_open_ = false;
  if (this->confirmation_pending_)
    esp_ble_confirm_reply(this->peer_, false);
  this->confirmation_pending_ = false;
  if (this->connected_ && !this->authenticated_ && !this->peer_was_bonded_)
    esp_ble_gap_disconnect(this->peer_);
  this->server_->set_pairing_enabled(this->connected_ && this->peer_was_bonded_);
  this->update_advertising_();
}

bool TellyBleRemote::wants_advertising_() const {
  return this->hid_service_ready_ && !this->connected_ && (this->pairing_open_ || this->has_bond_);
}

void TellyBleRemote::update_advertising_() {
  if (this->advertising_retry_pending_)
    return;
  const bool wanted = this->wants_advertising_();
  if (this->advertising_ == Advertising::IDLE && wanted) {
    this->advertising_ = Advertising::CONFIGURING;
    this->advertising_pending_ = WAIT_ADV_DATA | WAIT_SCAN_RESPONSE;
    if (esp_ble_gap_config_adv_data_raw(advertisement, sizeof(advertisement)) != ESP_OK ||
        esp_ble_gap_config_scan_rsp_data_raw(scan_response, sizeof(scan_response)) != ESP_OK)
      this->advertising_failed_();
  } else if (this->advertising_ == Advertising::ACTIVE && !wanted && !this->connected_) {
    this->advertising_ = Advertising::STOPPING;
    if (esp_ble_gap_stop_advertising() != ESP_OK)
      this->advertising_failed_(Advertising::ACTIVE);
  }
}

void TellyBleRemote::advertising_failed_(Advertising fallback) {
  ESP_LOGW(TAG, "Could not update remote advertising, retrying");
  this->advertising_ = fallback;
  this->advertising_pending_ = 0;
  this->advertising_retry_pending_ = true;
  this->set_timeout("advertising_retry", 1500, [this]() {
    this->advertising_retry_pending_ = false;
    this->update_advertising_();
  });
}

void TellyBleRemote::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  switch (event) {
    case ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT:
    case ESP_GAP_BLE_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT: {
      if (this->advertising_ != Advertising::CONFIGURING)
        break;
      const bool main_packet = event == ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT;
      const auto status = main_packet ? param->adv_data_raw_cmpl.status : param->scan_rsp_data_raw_cmpl.status;
      if (status != ESP_BT_STATUS_SUCCESS) {
        this->advertising_failed_();
        break;
      }
      this->advertising_pending_ &= ~(main_packet ? WAIT_ADV_DATA : WAIT_SCAN_RESPONSE);
      if (this->advertising_pending_ != 0)
        break;
      if (!this->wants_advertising_()) {
        this->advertising_ = Advertising::IDLE;
        break;
      }
      esp_ble_adv_params_t params{};
      params.adv_int_min = 0x30;
      params.adv_int_max = 0x60;
      params.adv_type = ADV_TYPE_IND;
      params.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
      params.channel_map = ADV_CHNL_ALL;
      params.adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY;
      this->advertising_ = Advertising::STARTING;
      if (esp_ble_gap_start_advertising(&params) != ESP_OK)
        this->advertising_failed_();
      break;
    }
    case ESP_GAP_BLE_ADV_START_COMPLETE_EVT:
      if (this->advertising_ == Advertising::STARTING) {
        if (param->adv_start_cmpl.status == ESP_BT_STATUS_SUCCESS) {
          this->advertising_ = Advertising::ACTIVE;
          ESP_LOGI(TAG, "Advertising as BT38B");
          this->update_advertising_();
        } else {
          this->advertising_failed_();
        }
      }
      break;
    case ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT:
      if (this->advertising_ == Advertising::STOPPING) {
        if (param->adv_stop_cmpl.status == ESP_BT_STATUS_SUCCESS) {
          this->advertising_ = Advertising::IDLE;
          this->update_advertising_();
        } else {
          this->advertising_failed_(Advertising::ACTIVE);
        }
      }
      break;
    case ESP_GAP_BLE_NC_REQ_EVT: {
      auto &request = param->ble_security.key_notif;
      if (!this->connected_ || !this->pairing_open_ || !same_peer(request.bd_addr, this->peer_)) {
        esp_ble_confirm_reply(request.bd_addr, false);
        break;
      }
      this->confirmation_pending_ = true;
      ESP_LOGI(TAG, "Compare code %06lu with the TV. If it matches, press Telly BLE Pair again.",
               static_cast<unsigned long>(request.passkey));
      break;
    }
    case ESP_GAP_BLE_PASSKEY_NOTIF_EVT:
      if (this->connected_ && this->pairing_open_ &&
          same_peer(param->ble_security.key_notif.bd_addr, this->peer_))
        ESP_LOGI(TAG, "The pairing passkey is %06lu",
                 static_cast<unsigned long>(param->ble_security.key_notif.passkey));
      break;
    case ESP_GAP_BLE_AUTH_CMPL_EVT: {
      const auto &auth = param->ble_security.auth_cmpl;
      if (!this->connected_ || !same_peer(auth.bd_addr, this->peer_))
        break;
      if (!auth.success || (!this->peer_was_bonded_ && !this->pairing_open_)) {
        ESP_LOGW(TAG, "Remote authentication failed or the pairing window expired (status 0x%02X)",
                 auth.fail_reason);
        esp_ble_gap_disconnect(this->peer_);
        break;
      }
      this->authenticated_ = true;
      this->has_bond_ = esp_ble_get_bond_device_num() > 0 || (auth.auth_mode & ESP_LE_AUTH_BOND) != 0;
      this->peer_was_bonded_ = this->has_bond_ && this->is_bonded_(this->peer_);
      this->confirmation_pending_ = false;
      this->pairing_open_ = false;
      this->cancel_timeout("pairing");
      this->save_subscription_();
      ESP_LOGI(TAG, "Remote link authenticated");
      this->update_ready_();
      break;
    }
    default:
      break;
  }
}

void TellyBleRemote::gatts_event_handler(esp_gatts_cb_event_t event, esp_gatt_if_t interface,
                                        esp_ble_gatts_cb_param_t *param) {
  if (interface != this->server_->get_gatts_if() && interface != ESP_GATT_IF_NONE)
    return;
  switch (event) {
    case ESP_GATTS_ADD_CHAR_EVT: {
      // ESPHome accepts both short and expanded UUIDs for the same GATT attribute.
      auto *service = this->report_->get_service();
      if (param->add_char.status == ESP_GATT_OK && service != nullptr &&
          param->add_char.service_handle == service->get_handle() &&
          esp32_ble::ESPBTUUID::from_uuid(param->add_char.char_uuid) == this->report_->get_uuid()) {
        this->report_handle_ = param->add_char.attr_handle;
      }
      break;
    }
    case ESP_GATTS_CONNECT_EVT:
      if (param->connect.link_role == 1 && !this->connected_)
        this->on_connect_(param->connect);
      break;
    case ESP_GATTS_DISCONNECT_EVT:
      if (this->connected_ && param->disconnect.conn_id == this->connection_id_)
        this->on_disconnect_();
      break;
    default:
      break;
  }
}

bool TellyBleRemote::is_bonded_(const uint8_t *peer) const {
  int count = esp_ble_get_bond_device_num();
  if (count <= 0)
    return false;
  std::vector<esp_ble_bond_dev_t> bonds(count);
  if (esp_ble_get_bond_device_list(&count, bonds.data()) != ESP_OK)
    return false;
  bonds.resize(count);
  return std::any_of(bonds.begin(), bonds.end(),
                     [peer](const esp_ble_bond_dev_t &bond) { return same_peer(bond.bd_addr, peer); });
}

void TellyBleRemote::on_connect_(const esp_ble_gatts_cb_param_t::gatts_connect_evt_param &connection) {
  this->advertising_ = Advertising::IDLE;  // Connecting stops legacy advertising.
  this->connected_ = true;
  this->connection_id_ = connection.conn_id;
  std::memcpy(this->peer_, connection.remote_bda, sizeof(this->peer_));
  this->peer_was_bonded_ = this->is_bonded_(this->peer_);
  if (!this->pairing_open_ && !this->peer_was_bonded_) {
    esp_ble_gap_disconnect(this->peer_);
    return;
  }
  this->subscribed_ = this->peer_was_bonded_ && this->saved_subscription_.enabled == 1 &&
                      same_peer(this->saved_subscription_.peer, this->peer_);
  this->subscription_->set_value({static_cast<uint8_t>(this->subscribed_), 0});
  this->server_->set_pairing_enabled(true);
  ESP_LOGI(TAG, "BLE host connected; requesting link encryption");
  const esp_err_t result = esp_ble_set_encryption(this->peer_, ESP_BLE_SEC_ENCRYPT);
  if (result != ESP_OK)
    ESP_LOGW(TAG, "Could not request link encryption: %s", esp_err_to_name(result));
}

void TellyBleRemote::on_disconnect_() {
  this->connected_ = false;
  this->authenticated_ = false;
  this->subscribed_ = false;
  this->key_pressed_ = false;
  this->peer_was_bonded_ = false;
  this->confirmation_pending_ = false;
  this->cancel_timeout("release_key");
  this->report_->set_value({0, 0});
  this->subscription_->set_value({0, 0});
  this->server_->set_pairing_enabled(this->pairing_open_);
  this->update_ready_();
  this->update_advertising_();
}

void TellyBleRemote::ble_before_disabled_event_handler() {
  this->hid_service_ready_ = false;
  this->advertising_ = Advertising::IDLE;
  this->advertising_pending_ = 0;
  this->report_handle_ = 0;
  this->pairing_open_ = false;
  this->advertising_retry_pending_ = false;
  this->cancel_timeout("pairing");
  this->cancel_timeout("advertising_retry");
  this->on_disconnect_();
}

void TellyBleRemote::save_subscription_() {
  if (!this->authenticated_)
    return;
  SavedSubscription value{};
  std::memcpy(value.peer, this->peer_, sizeof(value.peer));
  value.enabled = this->subscribed_;
  if (same_peer(value.peer, this->saved_subscription_.peer) && value.enabled == this->saved_subscription_.enabled)
    return;
  this->saved_subscription_ = value;
  this->subscription_preference_.save(&value);
}

void TellyBleRemote::update_ready_() {
  const bool ready = this->connected_ && this->authenticated_ && this->subscribed_ && this->report_handle_ != 0;
  this->ready_->publish_state(ready);
}

bool TellyBleRemote::send_report_(uint16_t usage) {
  // HOGP puts the report ID in the Report Reference descriptor, not in the payload.
  uint8_t report[]{static_cast<uint8_t>(usage), static_cast<uint8_t>(usage >> 8)};
  const esp_err_t result = esp_ble_gatts_send_indicate(this->server_->get_gatts_if(), this->connection_id_,
                                                      this->report_handle_, sizeof(report), report, false);
  if (result != ESP_OK) {
    ESP_LOGW(TAG, "Could not send HID report: %s", esp_err_to_name(result));
    return false;
  }
  this->report_->set_value(report, sizeof(report));
  return true;
}

void TellyBleRemote::press_key(uint16_t usage, uint32_t hold_ms) {
  if (!this->ready_->state) {
    ESP_LOGW(TAG, "BLE key needs an authenticated TV subscribed to HID reports");
    return;
  }
  if (this->key_pressed_) {
    ESP_LOGD(TAG, "Ignoring a key press while the previous key is still down");
    return;
  }
  if (!this->send_report_(usage))
    return;
  this->key_pressed_ = true;
  ESP_LOGD(TAG, "Sent consumer key 0x%04X for %u ms", static_cast<unsigned>(usage), static_cast<unsigned>(hold_ms));
  this->set_timeout("release_key", hold_ms, [this]() { this->release_key_(2); });
}

void TellyBleRemote::release_key_(uint8_t retries) {
  if (this->ready_->state && !this->send_report_(0) && retries > 0) {
    this->set_timeout("release_key", 40, [this, retries]() { this->release_key_(retries - 1); });
    return;
  }
  this->key_pressed_ = false;
}

}  // namespace esphome::telly_ble_remote
