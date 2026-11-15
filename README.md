# Universal Shack Controller

[Русская версия](README.ru.md)

Modular controller for rotators, LDG antenna tuners and relay antenna matrices. The first board is the Guition JC4880P443C_I_W (ESP32-P4 + ESP32-C6), using an 800×480 landscape display, ESP-IDF 5.5.5 and LVGL 9.6.0.

The screen contains a configurable viewport, initially 5×3 cells. Its field can be larger (up to 64×64 cells), with independent horizontal and vertical scrolling. Arrange full, compact, value, button and status widgets in the browser. Use a 3×3 G5500 widget with six remaining cells, fifteen small widgets, or another arrangement. Fit preserves proportions; Stretch scales both axes independently. Adaptive currently falls back to Fit.

Drag a widget title, empty space or the bottom rail to scroll. Device gestures retain their original widget until release, including when crossing another widget. Manual movement uses a renewable lease; lost touch cancels it. Use the page selector in the browser or tap the left/right ends of the bottom rail to change pages.

In the full rotator widget, touch or drag the circular scale to send a target immediately in either manual or automatic mode. No Go confirmation is required. The triangular button at the lower left shows M (manual) or A (automatic) and changes the mode. STOP appears below the target in the centre during motion. Tap the rotator name at the top to cycle through the configured rotators; this selects the device controlled by this large widget. The bottom status line has its own space below the widgets.

## Build and run

Install ESP-IDF **v5.5.5** with the ESP32-P4 tools and activate its `export.sh` environment. CMake ≥3.22, Ninja and Python are required.

```sh
python tools/build_web.py
python tools/build.py
```

The image is `build-p4/universal_shack_controller.bin`; complete programming arguments are in `build-p4/flash_args`. The board's C6 must run compatible ESP-Hosted SDIO slave firmware. This project builds the P4 host; it does not replace the C6 firmware automatically. Review the board revision before programming: this profile targets P4 revisions below 3.

Run the desktop simulator after the IDF build has downloaded LVGL:

```sh
python3 tools/build.py --host --test
python3 tools/serve.py --port 8080
```

Open **http://127.0.0.1:8080**. The simulator uses the same device core, layout, gestures and LVGL rendering, with explicitly simulated devices. Its saved configuration is in `build-host/state`; use `--state /path/to/directory` for another station. Physical and remote bindings in the preview are validated but rendered as simulated devices; no hardware or external device is controlled.

For a host build without ESP-IDF, obtain LVGL v9.6.0 separately and pass `--lvgl-dir /path/to/lvgl` to `tools/build.py --host --test`. A native C++20 compiler is required.

## Configure the board

1. On the welcome screen, tap **Connect Wi-Fi**, select your network and enter its password using the on-screen keyboard. Choose automatic addressing (DHCP) or enter a static IP address, subnet mask, gateway and optional DNS. After connection succeeds, tap **Keep connection** to save it. On first setup the device then opens the MQTT, devices and physical-controls wizard.
2. Open the displayed station address in your browser. Alternatively, join the `USC-xxxxxx` access point using the displayed eight-digit password and open **http://192.168.4.1**. Leading zeros are part of the password.
3. Enter device and I/O bindings in **Devices & I/O**. [Configuration reference](docs/configuration.md) describes channels and examples.
4. Arrange widgets in **Layout**. Choose the visible grid, field dimensions, widget positions, sizes and scale mode. Drag tiles to move them; drag their bottom-right corner to resize. Automatic placement uses 3×3 cells for a full rotator and 2×2 for a full tuner. The setup wizard extends the field when needed. The full tuner has two vertical power meters with numeric values below; its SWR reading and control buttons remain visible. Explicitly selected compact widgets keep their compact size. Switcher buttons show antenna numbers (1, 2, …) and OFF, with the largest text that fits each button.
5. Select **Apply trial**, check the result, then **Keep changes** within three minutes. Unconfirmed changes are discarded on timeout or restart. **Restore saved** discards the trial.
6. Network and physical-device changes made in the browser take effect after confirmation and **Restart controller**. Layout changes apply immediately. Wi-Fi configured on the device applies immediately and is saved separately after a successful connection. A restart stops active controls.

When widgets are configured, the controller starts on the first nonempty widget page. If widgets are added while the welcome screen is open, tap the highlighted **Start operating** button. A connected network has a secondary **Network settings** button. Reopen Wi-Fi settings from the bottom navigation strip. The welcome screen has an RU/EN language switch. To preview it on a computer, run `python3 tools/serve.py --onboarding --state /tmp/usc-welcome --port 8080` with a new state directory.

The generated access-point password is retained across restarts. An older generated password containing letters is replaced with eight digits on first startup of this version. A custom `apPassword` is preserved.

The optional API token is configured as `network.password`. Enter it in the login form when requested. Secret fields are omitted from configuration reads; omitted values are preserved on save. An explicit empty string clears a secret, except an AP password, which must contain 8–63 characters.

The wizard supports MQTT connection tests, UDP/MQTT device search, Yaesu and PWM rotators, LDG UART, relay outputs and expanders, and fixed-device buttons/joysticks. JP1 wiring and available pins are shown on the display. See [on-device setup](docs/onboarding.md).

## Interfaces and current coverage

- Local G5500/G800 control core, motion profiles, limits, manual leases, presets, PID/autotune compatibility API and the original full circular renderer.
- Local LDG UART protocol/controller, antenna and tuning automation, TCI telemetry, memory/full tune, bypass, modes and two antenna ports.
- Remote G5500 HUD over UDP, UART and RS-485; legacy Remote-LDGControl over HTTP/MQTT; USC devices over UDP/MQTT.
- GPIO, 74HC595 chains, PCF8575 and PCA9685 channel drivers. Relay matrices support ordinary/latching relays, per-input inhibit, break-before-make, PTT/TCI/RF checks and frequency rules.
- [HTTP/USC API](docs/api.md), [USB control API](docs/usb-api.md), binary OTA upload, confirmed/trial configuration, desktop simulation and English/Russian browser interface.

This is an initial integration, with [explicit compatibility limits](docs/compatibility.md). It does **not yet provide complete feature parity** with both donor applications. See that table before replacing an existing controller.

GPL-3.0-or-later; see [NOTICE](NOTICE) and the retained component licenses.
