# On-device setup

[Русская версия](onboarding.ru.md) · [Home](../README.md)

After saving the first Wi-Fi connection, the wizard offers MQTT, devices and physical controls. MQTT and device setup can be skipped. After each added device, the highlighted Add button adds another; No finishes that step. Accepted steps are saved when finishing or declining further setup; an unfinished device form is discarded. Local device changes apply immediately; changes to remote devices or network bindings require a restart. After the last widget is removed, My controller opens and offers Add a device and Settings. Reopen the wizard through Settings.

Binary settings use one clickable row with a label, current value and a switch. Tap the row or the switch to toggle the value. Other choices are shown as separate rows, with the selected option highlighted. Tap the desired row directly; tapping the selected row keeps that value. Scroll longer lists to see the remaining choices. Use the 1–32 slider to set the number of antennas; the current value appears above it. Button values are shown as numbered choices.

Select RU or EN in the top right corner of My controller, Settings, the setup wizard or Wi-Fi settings. The highlighted button shows the current language. The choice is saved immediately outside the wizard; in the wizard it is saved with Finish. The browser interface has its own language selector in the top bar.

## Devices and networking

Rotators support network controllers, simulation, Yaesu G5500/G800 and PWM. PWM supports two directions with separate speed, DIR+PWM and BTS7960. Choose GPIO / LEDC or PCA9685 for PWM generation; expander channels can be reassigned on the wiring page. Tuners support network, LDG UART and simulation. Antenna switches use GPIO, PCF8575, PCA9685 or 74HC595. Network switches, transceivers and amplifiers currently have placeholder pages.

UDP search uses G5500 HUD and USC discovery; legacy Remote-LDGControl uses mDNS followed by an HTTP API check. MQTT search becomes available after broker connection. For USC configure the matching reverse peer on the remote node: address/port and a shared key of at least 16 characters for UDP, or node ID and broker permissions for MQTT. Discovery alone does not authorize control. Retained metadata never replaces fresh device telemetry.

Widgets are placed automatically: rotators use a 3×3 full widget and tuners a 2×2 full widget. Their default size stays fixed; compact variants can be selected in the panel layout editor or browser. A new station starts with a 5×3 viewport and extends the field downward as needed. Existing widgets are not moved. Edit the layout through Settings → Layout or the browser Display layout tab.

## Wiring and physical controls

On the wiring screen select a signal, then Change assignment. A single highlighted frame encloses the proposed JP1 contact and its signal label. The frame follows changes to the assignment. Occupied pins show their owner and cannot be selected. Expander output channels can be assigned separately. I2C addresses are entered as decimal numbers, for example 32 is 0x20. Connect GPIO signals to the inputs of suitable relay and motor drivers.

An antenna switch independently offers a connection or None for PTT, TX inhibit and TCI. None removes that source requirement. Selected PTT/TCI sources must stay available and fresh. Break-before-make and exclusive antenna ownership always apply.

Buttons and joystick remain bound to the chosen device. Buttons use GPIO or PCF8575. Actions / axes lets you change button actions, indices, matrix input and axis inversion/assignment. Directions work while held; other actions trigger once per press. Joysticks need no calibration: center is half the ADC range, deadzone is 15% of half travel. Return controls to neutral before starting, after STOP or after context changes.

A new physical rotator is saved without invented position calibration. Existing calibration is preserved when reopening setup.

## Removing devices

On the display, open Settings → Remove a device, select the device and press Remove. The controller saves the change. Local devices and inputs apply without restarting; changes to remote devices or network bindings require a restart. Back cancels without changing the configuration.

In the browser, open Devices & I/O and press Remove beside the device. Then Apply trial and Keep changes. If Restart controller appears, press it to activate the change. Restore saved cancels a trial. Advanced JSON settings remain available for manual configuration.

Removal also clears the device's widgets, button/joystick bindings and automation rules. I/O modules, buses and remote connections are removed only when they are no longer used by another device. The removed device can be added again through setup. The antenna switch uses GND for its disconnected state. The browser refreshes a clean layout automatically after changes on the display; unsaved edits are retained. Use Reload from controller to discard an old draft.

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
