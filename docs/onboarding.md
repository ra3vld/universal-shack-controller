# On-device setup

[Русская версия](onboarding.ru.md) · [Home](../README.md)

After saving the first Wi-Fi connection, the wizard offers MQTT, devices and physical controls. MQTT and device setup can be skipped. Each added device offers Add another and Continue. Accepted steps are saved when finishing or declining further setup; an unfinished device form is discarded. Changing devices or bindings causes one restart followed by the dashboard. After the last widget is removed, My controller opens and offers Add a device and Settings. Reopen the wizard through Settings.

Select RU or EN in the top right corner of My controller, Settings, the setup wizard or Wi-Fi settings. The highlighted button shows the current language. The choice is saved immediately outside the wizard; in the wizard it is saved with Finish. The browser interface has its own language selector in the top bar.

## Devices and networking

Rotators support network controllers, simulation, Yaesu G5500/G800 and PWM. PWM supports two directions with separate speed, DIR+PWM and BTS7960. Choose GPIO / LEDC or PCA9685 for PWM generation; expander channels can be reassigned on the wiring page. Tuners support network, LDG UART and simulation. Antenna switches use GPIO, PCF8575, PCA9685 or 74HC595. Network switches, transceivers and amplifiers currently have placeholder pages.

UDP search uses G5500 HUD and USC discovery; legacy Remote-LDGControl uses mDNS followed by an HTTP API check. MQTT search becomes available after broker connection. For USC configure the matching reverse peer on the remote node: address/port and a shared key of at least 16 characters for UDP, or node ID and broker permissions for MQTT. Discovery alone does not authorize control. Retained metadata never replaces fresh device telemetry.

Widgets are placed automatically: the first rotator gets 3×3, other devices get compact widgets. A new station starts with a 5×3 viewport and extends the field downward as needed. Existing widgets are not moved. Edit the layout in the browser.

## Wiring and physical controls

On the wiring screen select a signal, then Change assignment. JP1 highlighting and labels update together. Occupied pins show their owner and cannot be selected. Expander output channels can be assigned separately. I2C addresses are entered as decimal numbers, for example 32 is 0x20. Connect GPIO signals to the inputs of suitable relay and motor drivers.

An antenna switch independently offers a connection or None for PTT, TX inhibit and TCI. None removes that source requirement. Selected PTT/TCI sources must stay available and fresh. Break-before-make and exclusive antenna ownership always apply.

Buttons and joystick remain bound to the chosen device. Buttons use GPIO or PCF8575. Actions / axes lets you change button actions, indices, matrix input and axis inversion/assignment. Directions work while held; other actions trigger once per press. Joysticks need no calibration: center is half the ADC range, deadzone is 15% of half travel. Return controls to neutral before starting, after STOP or after context changes.

A new physical rotator is saved without invented position calibration. Existing calibration is preserved when reopening setup.

## JP1

Schematic 2×13 view; align contact 1 with the board marking. Contact numbers differ from GPIO numbers. The mapping follows the [Expand IO sheet](https://github.com/ultramcu/guition-jc4880p443c-i-w/blob/master/schematic/03-expand-io_usb-fs-hs_lcd-backlight.webp).

| Contact | Signal | Contact | Signal |
|---|---|---|---|
| 1 | 3V3 | 2 | 5V |
| 3 | 3V3 | 4 | 5V |
| 5 | GND | 6 | GND |
| 7 | GPIO52 / ADC2 | 8 | GPIO33 |
| 9 | GPIO51 / ADC2 | 10 | GPIO31 |
| 11 | GPIO50 / ADC2 | 12 | GPIO30 |
| 13 | GPIO49 / ADC2 | 14 | GPIO29 |
| 15 | BOOT / GPIO35 | 16 | GND |
| 17 | GPIO34 | 18 | 3V3 |
| 19 | GPIO32 | 20 | C6 RX |
| 21 | GPIO28 | 22 | C6 TX |
| 23 | SDA / GPIO7 | 24 | C6 BOOT |
| 25 | SCL / GPIO8 | 26 | C6 RESET |
