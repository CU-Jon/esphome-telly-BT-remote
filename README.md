# ESPHome Telly Bluetooth Remote

Control a Telly TV from Home Assistant over Bluetooth Low Energy (BLE). The ESPHome device pairs with the TV as a remote and exposes all 18 TYRC-1 buttons in Home Assistant, including the top and bottom screen selectors. The package also adds a dedicated **Sleep** button.

An optional IR package adds the 18 infrared buttons from the TYRC-1 for the XIAO Smart IR Mate. The IR Mate's device configuration provides the transmitter and its IR learning controls.

## Requirements

- **Telly TV.** The tested model is the `TY55_1`.
- **An ESPHome-supported ESP32 with BLE and a network connection to Home Assistant.** The package uses no GPIO pins. The XIAO Smart IR Mate (ESP32-C3) is the only board tested with this package. [Buy the XIAO Smart IR Mate from Seeed Studio](https://www.seeedstudio.com/XIAO-Smart-IR-Mate-p-6492.html).
- **Home Assistant and ESPHome 2026.11.3 or newer.** The tested setup uses ESPHome Device Builder and the Arduino framework.

Use a node without `esp32_ble_tracker`, `esp32_ble_beacon`, or `esp32_improv`. If your Bluetooth proxy uses `esp32_ble_tracker`, run the Telly remote on a separate node.

## Install

Start with an editable ESPHome device configuration for your hardware.

- **Bluetooth only.** Create a device configuration for your ESP32 board with network access, `api:` for Home Assistant, and `logger:` for the pairing code. [ESPHome Device Builder setup](https://esphome.io/install/getting-started/)
- **XIAO Smart IR Mate.** Use the IR Mate's device configuration to keep access to its built-in IR emitter and receiver. [Seeed setup guide](https://wiki.seeedstudio.com/XIAO_IR_Mate_Smart_IR_Remote/) · [Seeed device YAML](https://github.com/Seeed-Studio/xiao-esphome-projects/blob/main/projects/xiao_smart_ir_mate/xiao_smart_ir_mate.yaml)

Install the Bluetooth package for either setup.

1. Copy the [`components/telly_ble_remote/`](components/telly_ble_remote/) folder and [`packages/telly_ble_remote.yaml`](packages/telly_ble_remote.yaml) into your ESPHome configuration directory. Keep those paths relative to your device YAML.
2. Include the package in your ESPHome device YAML. If the file already has a `packages:` section, add `telly_ble` under it.

   ```yaml
   packages:
     telly_ble: !include packages/telly_ble_remote.yaml
   ```

3. For IR controls on a XIAO Smart IR Mate, copy [`packages/telly_ir_remote.yaml`](packages/telly_ir_remote.yaml) alongside the Bluetooth package and add `telly_ir` to the same `packages:` section.

   ```yaml
   packages:
     telly_ble: !include packages/telly_ble_remote.yaml
     telly_ir: !include packages/telly_ir_remote.yaml
   ```

   The IR package uses `my_transmitter` from Seeed's device YAML. If your device uses a different transmitter ID, set `telly_ir_transmitter_id` under `substitutions:` in your device YAML. If your device YAML already defines the Telly IR buttons, remove the duplicate definitions when adding the package.

4. Build and install the configuration from ESPHome Device Builder. Open the device logs before pairing so you can see the confirmation code.

## Pair with the TV

1. On the Telly, open **Menu → Remote Control**. In Home Assistant, press **Telly BLE Pair** to open a 60-second pairing window. Select **Pair** on the TV when it appears.
2. If the TV shows a six-digit code, check that it matches the code in the ESPHome logs. Confirm on the TV, then press **Telly BLE Pair** again in Home Assistant to confirm on the ESP32.
3. When **Telly BLE Ready** turns on, try **Telly BLE Volume Down** or **Telly BLE Input**.

If the **Pair** button doesn't appear on the TV, look for `Advertising as BT38B` in the ESPHome logs. If the pairing window expires, press **Telly BLE Pair** again to start a fresh attempt.

## Use in Home Assistant

The remote buttons appear on the ESPHome device page. Add them to a dashboard or call them from a script or automation with `button.press`. **Telly BLE Ready** shows when the TV can receive button presses. [Home Assistant button actions](https://www.home-assistant.io/integrations/button/)

**Telly BLE Sleep** holds Power for 3.5 seconds to request that both screens turn off. [Telly's power button guide](https://telly.zendesk.com/hc/en-us/articles/32723230532628-How-to-Turn-Off-Your-Telly)

When you include the IR package, Home Assistant shows a second set of buttons named **Telly Power**, **Telly Volume Down**, and so on. Use them directly or set up a dashboard or automation to pick IR when **Telly BLE Ready** is off.

On the tested Telly, the Bluetooth link stays connected in standby. While **Telly BLE Ready** is on, a Bluetooth-only setup can send **Telly BLE Power** from Home Assistant. Keep **Telly BLE Pair** accessible on your dashboard for pairing.

### Telly Voice Assistant

**Telly BLE Red Button** and **Telly Red Button** send the red Voice Assistant key over Bluetooth and IR, respectively. With either button, the TV listens for audio from the handheld remote. The ESPHome device sends the key press only, so speaking into the TV after pressing the button won't register.

On the tested Telly, pairing the ESP32 unpairs the original remote from Bluetooth. The original remote still sends IR button presses, and its microphone requires a Bluetooth connection.

To use Telly's built-in microphone, say **Hey Telly** with hands-free voice enabled while the Smart Display is on. This works with both displays on or with only the Smart Display on. If both displays are asleep, wake the Telly first. [Telly Voice Assistant guide](https://telly.zendesk.com/hc/en-us/articles/32723532951188-How-to-Use-the-Telly-Voice-Assistant)

## Credits

Thanks to Jon Mayfield for documenting the TYRC-1 Bluetooth protocol. [Telly Remote project](https://github.com/jonmayfield/telly-remote#bluetooth) · [TYRC-1 remote manual](https://manuals.plus/telly-inc/tyrc-1-remote-control-manual)

## License

[MIT](LICENSE)
