# Compatibility and limits

[Русская версия](compatibility.ru.md) · [Home](../README.md)

The current firmware is an initial working integration. The following distinctions matter when replacing a donor controller.

| Feature | Current support |
|---|---|
| G5500 motion, PID, coast/limit logic, presets, manual owner/lease | Original portable code integrated; commands operate through the USC runtime |
| G5500 full circular screen | Original renderer and hit geometry; Fit/Stretch wrapper |
| G5500 settings, autotune and preset API | Native runtime API available; settings can be loaded from device configuration; complete persistent settings editor/migration remains unavailable |
| G5500 HUD | Client to existing G5500 firmware via UDP/UART/RS-485; P4 does not yet expose a legacy HUD server for its local axes |
| GS-232, rotctld, N1MM, PstRotator | Original parsers/tests imported; dedicated network listeners are not connected |
| Buttons / joystick | On-device setup, GPIO/PCF8575 and ADC2, fixed device binding, held control/neutral rearming; no joystick calibration |
| Encoder / Bluetooth SPP | Not connected; P4 has no classic Bluetooth SPP |
| LDG protocol, tune, bypass, antenna/mode, TCI policies | Portable IDF implementation integrated with UART and remote legacy adapters |
| LDG meter presentation | Full/compact/value widgets; full widget uses FWD/REF bars, fixed 1000 W linear range; original alternative meter styles and runtime scale selection are not exposed |
| Matrix | M×N patterns, ordinary/latching coils, PTT/inhibit, TCI/RF gates, feedback, band rules; whole-matrix break-before-make |
| GPIO / PCF8575 / PCA9685 / 74HC595 | Local drivers and resource validation; ADC1/ADC2 feedback and native LEDC PWM |
| Runtime layout / pages / independent field / gesture ownership | Implemented; browser editor, shared render/hit transform |
| Adaptive layout | Falls back to Fit; per-widget adaptive redesign is not implemented |
| Different screens / MCU | Core and rendering are portable; only JC4880P4 has an installed physical board profile |
| Wi-Fi, MQTT TLS, HTTP API, mDNS, binary OTA | P4 adapters present; C6 slave firmware is a prerequisite |
| Device wizard | MQTT, UDP/MQTT discovery, local devices, JP1, inputs, automatic widgets and dashboard handoff |
| On-device Wi-Fi setup | Network scan, keyboard, DHCP/static IPv4, connection check and confirmed save; fallback AP with generated eight-digit password |
| Home Assistant discovery, original cloud/USB installer, scheduled OTA, original diagnostics/logging pages | Not ported |
| Amplifiers / transceivers | No device modules yet; TCI is currently a telemetry/safety source |

The desktop checks software behavior with simulated devices. An ESP-IDF build proves compilation/linking, not physical operation. Before using connected equipment, verify display/touch orientation, C6 link, I/O idle levels and inhibit polarity, sensor endpoints, STOP/lease timeout under load, relay feedback and loss-of-link behavior on the assembled station. Render/control scheduling and memory headroom on actual P4 hardware still need measurement.
