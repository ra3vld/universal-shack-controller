# Configuration

[Русская версия](configuration.ru.md) · [Home](../README.md)

Configuration version 1 contains `revision`, `layout`, `hardware`, `devices`, `network` and `automation`. Start with [simulation](../examples/simulation.json), [remote devices](../examples/remote.json) or [PCF8575 matrix and UART LDG](../examples/pcf-matrix.json). Example addresses and pins must be changed to match your station. They are not a wiring diagram for an assembled controller.

The browser provides a device wizard, grouped settings, typed I/O and network fields, band-rule rows and advanced JSON. Read the current configuration before editing and retain its revision. Widget and device IDs are stable identifiers; labels can change independently.

## Layout

Each page has `viewportCols`, `viewportRows`, `cols`, `rows` and `widgets`. Viewports are 1–16 cells per axis; fields are at most 64×64. Up to 16 pages and 256 widgets per page are accepted. Overlap, duplicate IDs, missing devices and undersized widgets are rejected. A widget uses `id`, `type`, `device`, `col`, `row`, `cols`, `rows`, `scale`; a value adds `parameter`, a button adds `action` and `index`.

| Type | Minimum cells | Canonical graphic |
|---|---|---|
| `rotator.full` | 3×3 | 480×456 |
| `rotator.compact` | 2×1 | 320×152 |
| `tuner.full` | 2×2 | 320×304 |
| `matrix.full` | 3×2 | 480×304 |
| `tuner.compact`, `matrix.compact` | 2×1 | 320×152 |
| `value`, `button`, `status` | 1×1 | 160×152 |

On the 800×480 display, the bottom status line uses 24 pixels. The default 5×3 viewport therefore has 160×152-pixel cells: default-sized widgets render pixel for pixel, without scaling. Resizing a widget or changing the viewport grid applies the selected scale mode.

Values include `az`, `el`, `speedAz`, `speedEl`, `forward`, `reflected`, `swr`, `voltage`, `antenna` and `mode`. Buttons are most useful for `stop`, `preset`, `memory_tune`, `full_tune`, `bypass`, `antenna`, `disconnect`, `reset_fault`. A compact matrix uses `index` to select its input. Matrix arrow buttons page through all inputs/antennas; the highlight shows the confirmed route.

## Channels and wiring

Bindings use `{"device":"outputs","channel":0,"inverted":false}`. Inversion applies at the channel boundary. Output ownership is exclusive. A bus/address, GPIO or UART cannot be assigned twice. The built-in touch bus is I²C port 0, SDA7/SCL8; GT911 addresses 0x5D/0x14 are reserved. A second bus can use port 1 and available pins. Addresses in JSON are decimal.

| Driver | Configuration | Behavior |
|---|---|---|
| `gpio` | `pins`, boolean `outputs`, boolean `safe` arrays | Direct digital inputs/outputs |
| `mt6701`, `as5600` | `bus`, `address` (default 6 or 54) | I²C magnetic angle input, one normalized channel; invalid magnet/status is unavailable |
| `ledc` | `pins`, `frequency`, numeric `safe` | Native PWM outputs, levels 0…1 |
| `adc` | `pins` | ADC1/ADC2; normalized raw readings 0…1 |
| `74hc595` | `channels`, `data`, `clock`, `latch`, `oe`, `safe` | 8–128 channels in multiples of eight; Q0 is the nearest chip's bit 0; OE active low |
| `pcf8575` | `bus`, `address` 32…39, `channels:16`, `outputs`, `safe` | Inputs released high, two-byte writes; configured output pins are not physical feedback |
| `pca9685` | `bus`, `address`, `channels:16`, `frequency`, `safe` | 24…1526 Hz shared by all 16 channels, values 0…1; 0/full-off and 1/full-on |

Every output has an explicit startup/safe level. Motor directions and PWM must be logically off; matrix inhibit must be asserted. Matrix outputs must match the safe pattern; latching coils must all be off. Use driver transistors/isolators and flyback protection for relays, suitable motor drivers, and electrical biasing that keeps TX inhibited while the MCU is booting or disconnected. PCF8575/PCA9685/74HC595 pins do not drive relay coils directly. Direct GPIO inhibit pins are asserted before relay buses start; an expander cannot guarantee its power-up level before communication begins.

Display, touch, SDIO, USB, memory, audio and SD pins are reserved. The board profile permits RS-485 TX26/RX27; do not enable the LED sharing GPIO26. RS-485 peers also require an available `de` GPIO connected to the transceiver. Verify physical connector routing against the BSP pin map.

## Devices

All devices use `id`, `label`, `kind` (`rotator`, `tuner`, `matrix`) and `driver`.

- `simulation`: explicit simulation, available on desktop and board. Simulated RF evidence never authorizes a physical switch.
- Local rotator: `axes` (one or two), each with `positive`, `negative`, optional `speed`, `feedback`, `minimum`, `maximum`, `rawMin`, `rawMax`, `calibrated`. Optional `points:[{"raw":0.1,"angle":0},…]` enables 2–32-point interpolation. Angles increase; raw readings must be strictly monotonic in either direction. Keep `calibrated:false` until the endpoints are measured. `settings` accepts original `/api/settings` form fields at startup.
- Local tuner: `uart` (not console UART0), `tx`, `rx`, `baud` (default 38400), optional `voltage`, original `antennaSettings` and `tuningSettings`. Check the LDG serial voltage levels and wiring before connecting.
- Remote USC: `driver:"usc"`, `peer`, `remoteDevice`.
- G5500 HUD client: `driver:"g5500_hud"`, `peer`, `node`. Supply the node ID as a decimal string to preserve all 64 bits in a browser.
- Legacy LDG: `driver:"ldg_http"` or `"ldg_mqtt"`, `peer`. Only a peer reporting local tuner state is accepted; chained HUD state is rejected.

Rotator drives use `drive:0` (Yaesu), `drive:1` (two digital directions plus PWM speed), `drive:2` (RPWM/LPWM plus ENABLE in `speed`), or `drive:3` (DIR in `positive` plus PWM in `speed`, without `negative`). Native PWM uses `ledc`; PCA9685 remains available for PWM bindings. Set motion limits, speed settings and position calibration for your mechanics before operating a physical drive. The wizard does not invent position calibration.


## Antenna matrix

`matrix` defines `inputs` (1–16), `antennas` (1–32), logical `outputs` (1–128), `safe` and `connections`. Each connection gives `input`, `antenna`, and a full logical `bits` pattern. Device-level `outputs`, `inhibit`, `ptt` and optional `feedback` arrays bind physical channels. Optional `rfDevice` adds mandatory fresh, real zero-power evidence. When that device is missing, stale or simulated, switching stays blocked.

Ordinary relays use one output per bit. With `latching:true`, use two outputs per bit in SET, RESET order. `pulseMs` controls coil time; `breakMs` and `settleMs` control switching delays. Timing bounds and timeout are validated. Feedback has one input per logical relay bit. Without feedback the reported evidence is **applied**, not verified physical position.

Switching asserts all inhibits, breaks the entire matrix, waits, makes the requested pattern, checks feedback, then releases inhibit only for connected inputs. It rejects duplicate antenna ownership and shared active coil ownership. By default every input needs fresh hardware PTT and TCI RX/non-TUNE state. `matrix.requirePtt:false` or `matrix.requireTci:false` disables only that source check. `matrix.useInhibit:false` permits an empty inhibit binding array. The device wizard exposes these choices as **None**. Missing fields preserve the old strict behavior. Loss of that evidence during a transition faults the matrix and keeps inhibit asserted. Selected sources must be configured and fresh. Break-before-make and exclusive antenna ownership remain active even when all optional signals are set to None.

`automation` is an array of `{device,input,fromHz,toHz,antenna}` rules with inclusive frequency bounds. Rules use the selected TCI transmitter frequency after stable RX. Overlapping ranges for an input are rejected. Outside configured ranges that input is disconnected. Manual selection suppresses automation until the active rule changes. Negative `antenna` disconnects that input.

## Network

`wifiSsid`, `wifiPassword`, `wifiDhcp`, `wifiIp`, `wifiNetmask`, `wifiGateway`, `wifiDns`, `apPassword`, `nodeId`, `password` (HTTP API token), `udpPort`, `mqttUri`, `mqttUser`, `mqttPassword`, `tciUri`, `tciReceiver`, `peers` are supported. The generated AP password has eight random decimal digits and is retained in NVS. TLS MQTT uses the ESP-IDF certificate bundle.

`wifiDhcp` defaults to `true`. For a static address set it to `false` and supply `wifiIp`, `wifiNetmask` (default `255.255.255.0`) and `wifiGateway`. An empty `wifiDns` uses the gateway. Addresses must be IPv4; the mask must be contiguous, and the gateway must be a different host in the same subnet. The static station subnet must not overlap the fallback access point at `192.168.4.1`.

The device's Wi-Fi wizard scans nearby networks, supports manual SSID entry and checks a connection before saving. It allows 30 seconds to connect and 60 seconds to confirm the result. Cancel, failure or expiry restores the previous Wi-Fi settings. The access point remains available. If another configuration change occurred while the wizard was open, reopen the wizard before saving.

Each peer has an `id` and `transport`:

- `udp`: numeric `host`, `port`; generic USC requires a shared `key` of at least 16 characters. Legacy HUD uses its existing endpoint/identity protocol. Bind the correct source port on both ends.
- `mqtt`: peer IDs are USC node IDs; configure broker ACLs for their `usc/<node>/in/<sender>` topics. Retained input messages are rejected.
- `uart`, `rs485`: legacy HUD only; `uart`, `tx`, `rx`, `baud`, and `de` for RS-485. Framing uses the original HUD UART codec.
- `ldg_http`: `url`, optional `username`, `password`.
- `ldg_mqtt`: `baseTopic` ending before `/state` and `/command`.

Network changes made in the browser require confirmation and restart. The running transport retains the boot configuration until then. Station Wi-Fi changed and confirmed through the device wizard applies immediately; unrelated network settings are preserved.

## On-device setup and controls

Optional top-level `setup` stores `completed`, `language` (`ru`/`en`), `brightness` (5–100) and independent `webWidgets`. Each web widget has `id`, `device`, `size` (`full`, `medium`, `small`), `type`, and optional `parameter`, `action`, `index`, `input`, `caption`. Without `webWidgets`, every device receives a full browser card; an explicit empty array hides all browser cards. Existing configurations with devices are treated as already configured when this field is absent. Optional `controls` is an array of profiles: `id`, `target`, `buttons` and optional `joystick`. Each button has `channel` (a normal I/O binding), `action`, zero-based `index` and optional matrix `input`. Directions are `az-`, `az+`, `el-`, `el+`; other choices depend on the device.

A joystick has `x`/optional `y` analog bindings, `invertX`, `invertY`, `swap`, `deadzone` (default 0.15 of half travel), and `hysteresis` (0.02). Its center is fixed at half the ADC range; there is no calibration step. Inputs require a neutral state before starting and after context changes. See [on-device setup](onboarding.md).

Optional `network.legacyDevice` selects one local/simulated rotator for logger commands. `n1mmPort`, `pstPort`, `gs232Port`, `rotctldPort` default to 12040/1234/4533/4534; set a port to 0 to disable it. These LAN listeners have no HTTP authentication; enable them only on a trusted station network and restart after changing them. They retain the target’s mode, setup lock and motion protections.

## Peripheral configuration

See [inputs, integrations and updates](peripherals.md) for `setup.backlight`, calibrated input profiles, `network.bluetooth`, serial/token Modbus peers, `haDiscovery`, N1MM report fields and `setup.firmware`.
