# Compatibility and limits

[Русская версия](compatibility.ru.md) · [Home](../README.md) · [Feature inventory](features.md)

USC uses a multi-device configuration and API. The [inventory](features.md) lists 84 donor capabilities and identifies the available interface for each. The installed board profile is JC4880P443C_I_W, ESP32-P4 with an ESP32-C6 Wi-Fi coprocessor, landscape 800×480.

The following donor capabilities are deliberately not presented as complete ports:

| Reference | Scope | Reason and usable alternative |
|---|---|---|
| E1 | Other donor MCU/display profiles, LCD1602, camera, LAN8720/W5500, native Classic SPP and panel rotation | Those board drivers and display configurations do not describe this P4 panel; P4/C6 cannot provide native Classic SPP. External HC-05 SPP and ADC automatic brightness are supported; use the supported P4 display and Wi-Fi or retain the donor on its own board. |
| E2 | Exact donor HTTP/WebSocket/USB command contracts, LDGControl-IDF HTTP API v2 remote panels and Logger Bridge compatibility | USC commands address multiple devices and use USC epochs, revisions and operation results; the existing LDG adapters implement the older Remote-LDGControl HTTP/MQTT contract. A v2 adapter must preserve source tokens, recipient uptime, deduplication and completion reconciliation before it can be advertised as compatible. Use USC/1 between USC controllers, or keep both ends of an LDGControl-IDF v2 installation on that firmware. |
| E3 | P4 as the original G5500 UDP/UART/MQTT HUD server | The original server identities are not assigned across local USC devices on those transports. HUD clients, USC/1 peers and token Modbus RTU HUD/local-controller roles are available; UART and Modbus support AUX/BUSY gating. |
| E7 | Exact donor MQTT telemetry/command topics | USC uses its own per-device MQTT Discovery entities and command/state topics to avoid merging multiple devices into a single donor identity. Home Assistant discovery, broker TLS, availability and configured peers are supported; applications requiring the exact donor topic contract need an adapter. |
| E8 | Automatic donor NVS import, donor signed release manifests, scheduled release checks, original installers and cloud linking | Their storage schemas, board images, signing identities and hosted provisioning belong to different applications. Configure USC explicitly; file/USB, URL, configurable GitHub Releases and authenticated ArduinoOTA updates validate a P4 inactive-slot image, with bootloader rollback. Release checks are operator-initiated; the repository can be filled after publication. |
| E9 | Donor diagnostic pages, persistent reboot/measurement histories and triple-Reset repair mode | The donor diagnostics/recovery services depend on their firmware's storage and startup machinery. USC provides current device/system errors, USB access, a fallback AP, trial rollback, image identity and rendering/stack diagnostics, but does not reproduce those histories or the three-Reset gesture. |

A successful build, a simulator run, a frame captured from P4 and network-controller telemetry are different checks. ADC, magnetic sensors, motor stages, relay feedback and RF interlocks must be checked on the relevant assembled hardware. The UI does not label a simulated device as physical.

Local settings, presets and applied autotune/coast results use USC's confirmed configuration. Existing native-device settings and the display layout can be edited on the panel; the browser additionally provides grouped settings, multipoint calibration and experiment controls. Remote motor settings remain on their owning controller, accessed through the configured HTTP proxy or its own settings page.
