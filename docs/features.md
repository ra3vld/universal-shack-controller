# Donor firmware functionality

[Русская версия](features.ru.md) · [Home](../README.md)

The table lists user-facing capabilities of G5500 Fork `77a9948` and LDGControl-IDF `6ff540f`, including the Remote-LDGControl compatibility input identified in NOTICE; each row describes one capability in one sentence.

“Yes” means an implementation exists in USC, not acceptance of every hardware variant; omitted capabilities and reasons are listed in [compatibility](compatibility.md).

| ID | Capability | Description | Status |
|---|---|---|---|
| G01 | G5500/G800 models | The controller supports dual-axis G5500 and single-axis G800DXA/G800SA mechanics. | Yes |
| G02 | Drive interfaces | Each local axis uses Yaesu relays, separate direction/PWM, DIR/PWM or BTS7960 outputs. | Yes |
| G03 | PWM and inversion | Output channels have explicit safe levels, optional speed/enable channels and polarity inversion. | Yes |
| G04 | Motion profiles | Variable-speed axes accelerate and brake using the original motion planner. | Yes |
| G05 | Regulators | Each axis independently uses a simple regulator or cascade position/velocity PID. | Yes |
| G06 | Active hold | Cascade control can resume holding when the stopped antenna drifts from its target. | Yes |
| G07 | Motion tuning | Per-axis speeds, ramps, kick, feedforward, gains, tolerances, timing and stall limits are editable. | Yes |
| G08 | Control frequency | The operator selects a 50, 100 or 200 Hz control loop. | Yes |
| G09 | Autotune | An explicitly started experiment measures motion and proposes regulator parameters with a separate Apply action. | Web/API |
| G10 | Coast measurement | A fixed-speed drive can measure coast in both directions before applying a stopping allowance. | Web/API; drive dependent |
| G11 | Mechanical ranges | AZ and EL ranges support negative starts, nonstandard spans and azimuth overlap. | Yes |
| G12 | External azimuth interpretation | External commands select the shortest equivalent bearing or an exact mechanical angle. | Yes |
| G13 | Two-point calibration | Each local axis maps independent sensor endpoints to its mechanical range. | Yes |
| G14 | Multipoint calibration | A local axis interpolates a monotonic table of 2–32 sensor/angle pairs. | Web/configuration |
| G15 | ADC feedback | Potentiometer feedback uses normalized ADC1 or ADC2 readings. | Yes |
| G16 | Magnetic feedback | MT6701 and AS5600 I²C sensors provide read-only position feedback independently per axis. | Driver/configuration |
| G17 | Motion protection | Range limits, stale/invalid feedback, stall detection and reverse delays guard drive outputs. | Yes |
| G18 | STOP and error reset | STOP cancels motion while a separate reset clears eligible motion errors. | Yes |
| G19 | Operating modes | Manual, automatic and one-hour automatic modes preserve the original target-admission policy. | Yes |
| G20 | Manual confirmation | External targets wait for confirmation unless automatic mode or that protocol’s manual-follow setting permits motion. | Yes |
| G21 | Presets | Four named target positions can be saved persistently and recalled. | Yes |
| G22 | Held movement | Buttons and swipes renew a source-bound movement lease that expires after loss of input. | Yes |
| G23 | Physical buttons | GPIO and PCF8575 buttons bind directly to a configured device and action. | Yes |
| G24 | Analog joystick | An analog joystick supports inversion, axis swap, dead zone, hysteresis and neutral rearming. | Yes; endpoint/centre calibration |
| G25 | Rotary encoder | A physical quadrature encoder sets the target angle with configurable step and direction. | Yes; alternative to joystick |
| G26 | N1MM UDP | The N1MM UDP listener accepts original logger target packets. | Opt-in logger target |
| G27 | PstRotator UDP | The PstRotator UDP listener uses the imported command parser. | Opt-in logger target |
| G28 | GS-232 TCP | A GS-232 TCP session accepts original target, query and stop commands. | Opt-in logger target |
| G29 | Hamlib rotctld | A rotctld-compatible TCP session supports direct compatible application control. | Opt-in logger target |
| G30 | Logger reports | The donor sends periodic N1MM-style position reports to a separate configured host. | Yes; separate host/port/interval |
| G31 | HUD catalogue | A panel keeps multiple rotator bindings and changes the selection of its full rotator widget. | Yes |
| G32 | HUD transport | Existing G5500 controllers connect over UDP, UART, RS-485 or MQTT. | Client; server exception E3 |
| G33 | Radio UART bridge | The donor supports transparent radio UART links with configurable polling and AUX/BUSY gating. | Yes; AUX/BUSY gate |
| G34 | Shared Modbus bus | The donor coordinates controllers and panels on a token-based Modbus RTU bus. | HUD and local-controller roles |
| G35 | Bluetooth | Classic SPP or an external HC-05 supplies a wireless serial control channel. | External HC-05 on P4 |
| G36 | Ethernet | Donor board profiles use LAN8720 or W5500 alongside Wi-Fi and recovery access. | Not ported: E1 |
| G37 | Camera | A camera-equipped donor board streams an antenna-monitoring image into its web interface. | Not ported: E1 |
| G38 | Donor boards and screens | The donor supports its ESP32/S2/S3/C3 boards, graphical panels, touch chips and LCD1602. | Not P4 profiles: E1 |
| U01 | Full independent web controls | The web dashboard operates each configured device without opening the display mirror. | Yes |
| U02 | Numeric and dial targets | Rotator targets can be entered numerically or selected on a circular dial. | Yes |
| U03 | Keyboard control | The donor allows desktop arrow keys to hold rotator movement. | Yes; select a rotator card first |
| U04 | Stationary smoothing | Stopped rotor indications use five seconds of settling followed by the donor’s two-second smoothing constant. | Yes; display only |
| U05 | Display brightness | Manual and calibrated automatic brightness settings are saved from the panel or browser. | Manual and ADC automatic brightness |
| U06 | Alternative display layouts | The donor adapts its layouts and rotation to its supported panel geometries. | P4 landscape; E1 |
| L01 | Tuner telemetry | LDG UART reports forward power, reflected power and SWR with validity and age. | Yes |
| L02 | Bands | Band detection covers the original 160–6 metre band table. | Core/configuration |
| L03 | Tune operations | MEM TUNE and FULL TUNE run as distinct guarded tuner operations. | Yes |
| L04 | Bypass | BYPASS changes the tuner path while preserving the controlled-mode policy. | Yes |
| L05 | Tuner modes | Manual, automatic and controlled tuning modes are independently selectable. | Yes |
| L06 | Controlled policy | Controlled tuning skips unnecessary memory tuning and suppresses endless retries on a constant mismatch. | Yes |
| L07 | Full fallback | The operator configures the SWR threshold and fallback from memory to full tuning. | Yes |
| L08 | Antenna ports | ANT1 and ANT2 select the tuner’s internal antenna ports. | Yes |
| L09 | Automatic antenna table | An eleven-band table selects the antenna automatically while respecting manual priority. | Yes |
| L10 | TCI radio state | TCI supplies future transmit frequency, split, XIT, TRX and TUNE state. | Yes |
| L11 | RF interlocks | Antenna/tune automation checks fresh radio and RF state before changing hardware. | Yes |
| L12 | Power presentation | Meters support a configurable power range, logarithmic scale and bar or needle presentation. | Yes |
| L13 | Antenna names | The donor allows independent names for the tuner’s two internal ports. | Yes |
| L14 | History charts | The browser retains thirty minutes of forward/reflected power and SWR history. | Yes |
| L15 | TX history and markers | The donor charts can skip receive time and mark band, mode and antenna transitions. | Yes |
| L16 | Tuner simulator | The tuner simulator animates its meters and runs visible timed tuning cycles. | Yes |
| L17 | External antenna routing | Frequency rules coordinate local or remote switch routes and confirm their resulting state. | USC matrices |
| L18 | Sixteen-port switch simulation | The donor’s virtual external switch provides sixteen commandable ports. | USC simulation up to 32 ports |
| L19 | Remote tuner | A separate display panel controls another LDG controller over its network API. | Legacy HTTP/MQTT; v2 exception E2 |
| L20 | Correlated operations | Commands distinguish acceptance, completion, expiry, conflicts and unknown results. | USC API; legacy completion unknown |
| S01 | HTTP and USB APIs | The device exposes authenticated HTTP and framed USB APIs for state, commands, settings and firmware uploads. | USC contracts; E2 |
| S02 | Live web transport | The browser receives live state and an optional compressed stream of physical display frames. | USC transport; E2 |
| S03 | Wi-Fi and fallback AP | Wi-Fi station mode, a fallback access point, network scan and DHCP/static IPv4 are configurable. | Yes |
| S04 | mDNS | The controller advertises an optional local hostname and HTTP service. | Yes |
| S05 | MQTT and TLS | Optional MQTT peers use configurable broker credentials and certificate-verified TLS. | Partial: E7 |
| S06 | Home Assistant | The donors publish MQTT discovery entities for telemetry, commands and diagnostics. | USC per-device discovery; E7 |
| S07 | Logger Bridge | The donor LDG API provides the extended command context used by Logger Bridge. | Not compatible: E2 |
| S08 | Persistent settings | Versioned settings use confirmed storage and rollback of unconfirmed trials. | Yes |
| S09 | First-run setup | On-device setup discovers network devices and creates local devices, wiring and control bindings. | Yes |
| S10 | NVS migration | Donor firmware imports its own prior NVS settings without destroying old records. | Not automatic: E8 |
| S11 | Firmware file update | A local BIN upload writes the inactive application slot and activates it only after image validation. | Yes |
| S12 | Update rollback | The bootloader can return from an unacknowledged new application image. | Yes |
| S13 | Release and URL updates | The donors check releases or download an explicitly selected firmware URL. | Yes; release repository configurable |
| S14 | Signed release manifests | LDG verifies a release manifest’s signature and image SHA-256 before activation. | Not ported: E8 |
| S15 | ArduinoOTA | Supported donor builds accept the Arduino network update protocol. | Yes; temporary authenticated window |
| S16 | USB installer and cloud linking | Donor installers provision their boards and optionally link them to their hosted service. | Not ported: E8 |
| S17 | Runtime diagnostics | Memory, stacks, rendering, image identity, connection state and current device errors are readable. | Partial: E9 |
| S18 | Persistent diagnostic history | The donor records reboot history, retained failures and detailed diagnostic logs. | Not ported: E9 |
| S19 | Reset-triggered recovery | Three physical Reset presses enter the donor’s dedicated repair mode without erasing calibration. | Not ported: E9 |
| S20 | Time and scheduled maintenance | The donors use wall-clock synchronization for TLS and scheduled release checks. | NTP available; release scheduling E8 |
