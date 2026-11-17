# Inputs, integrations and updates

[Русская версия](peripherals.ru.md) · [Home](../README.md) · [API](api.md)

## Display and wiring

Open **Network → Automatic brightness** in the browser or **Settings → Display brightness** on the panel. Manual brightness is 5–100%. Automatic mode reads a photoresistor divider through a configured ADC channel, filters the reading and fades between the minimum and maximum brightness. If the input fails, the manual value is used.

Connect a photoresistor and a fixed resistor in series between **3.3 V** and **GND**, with the midpoint connected to the selected ADC GPIO. A 10 kΩ resistor is a useful starting value. Use the available ADC pins offered for this board. Save the GPIO, then capture **darkness** and **light** in their actual conditions; either divider polarity is supported. Set comfortable minimum and maximum brightness and enable automatic mode. Newly assigned hardware requires a restart when the interface requests it.

**Devices & I/O → Hardware buses and channels** displays a top view of PCF8575 (24 pins), PCA9685 (28 pins) and 74HC595 (16 pins). Selecting a channel highlights its physical IC pin; chained 74HC595s also show the chip number. The on-device channel picker shows the same map. Check the package and its pin-1 mark against the component before connecting it. Pin maps follow the [TI PCF8575](https://www.ti.com/lit/ds/symlink/pcf8575.pdf), [NXP PCA9685](https://www.nxp.com/docs/en/data-sheet/PCA9685.pdf) and [TI SN74HC595](https://www.ti.com/lit/ds/symlink/sn74hc595.pdf) datasheets.

The display grid uses one common zoom factor for both axes. Default widget sizes remain adjacent when the visible grid is enlarged. Fit preserves a widget's proportions inside its assigned span; Stretch fills a deliberately different span.

## Buttons, PTT and TX inhibit

Use **Devices & I/O → Physical controls → Add button** in the browser or **Settings → Physical controls → Add button** on the panel. Choose the target device, a free GPIO or expander channel, and an action. Each button can be edited or removed separately. Antenna, route, preset and mode actions require their particular value; antenna selection chooses that antenna rather than cycling. Direction buttons run while held and stop on release. Normally open buttons connect their assigned input to GND with **Active LOW** enabled.

**Add PCF8575** creates a configuration entry; it does not detect hardware. Connect that chip to the configured I²C bus and use its actual address. One expander can share its channels between buttons for several devices and relay outputs. Occupied channels are disabled in the picker and dimmed in the diagram; the selected pin has an outline. A GPIO becomes available again when its button is removed or rebound. Save controls after editing. The setup wizard's existing button sets remain available as a shortcut.

For a local antenna switch, **PTT** is the transmit-status input and **TX inhibit** is the inhibit output. Choose their source in the device wizard, or open **PTT / TX inhibit** in the existing device's settings to enable, rebind or invert each signal. Both can use PCF8575 channels, including free channels of the relay expander; output-capable expanders are also available for inhibit. Channels cannot be shared with another function. The inhibit channel's saved safe level follows its polarity and asserts the inhibit. Direct GPIO inhibit is asserted before bus initialization; an expander receives its safe pattern during initialization. Wire the radio inhibit interface so startup or loss of expander power/communication does not allow unsafe switching; software cannot force a new output level over a failed bus.

## Encoder and joystick

Open **Devices & I/O → Physical controls**, choose a rotator and add either a joystick or an encoder. Review the assigned GPIOs before saving. On the panel use the physical-controls wizard to add a profile and **Settings → Physical controls** to edit it. Bindings belong to a device, independently of the widget currently shown.

Connect encoder A and B to the assigned digital inputs, common to GND, and optionally a normally open pushbutton to its assigned input and GND. Inputs use pull-ups. Choose AZ/EL, degrees per detent and direction. One full quadrature cycle makes one configured step; reversals and invalid two-bit jumps do not make extra steps. The optional encoder button stops motion and changes AZ/EL. An encoder can replace a joystick in the same profile. Its target follows the normal mechanical limits. The software samples the inputs; use a hand-operated encoder rather than a high-frequency shaft sensor.

For each joystick axis, capture its minimum end, released centre and maximum end. The saved normalized readings must be ordered with at least 0.05 between adjacent points. Then adjust inversion, axis swap, dead zone and hysteresis in the profile settings. Before movement, release the stick to neutral; it must remain there for the rearming interval. Saving or changing an input profile cancels its previous held control.

## Serial and Bluetooth

Open **Devices & I/O → Serial connections**. Choose the service, rotator, UART and actual TX/RX GPIOs. A UART and its pins cannot be shared with LDG, another peer or Bluetooth. Match baud, parity and stop bits at both ends; advanced line settings are available in the configuration JSON. Save and restart to apply serial wiring.

For **Bluetooth SPP / HC-05**, connect an external Classic SPP module's TX to P4 RX and RX to P4 TX, using 3.3 V logic and common GND. Supply power according to the module board's specification. Match its data baud rate (normally 9600) and optionally connect **STATE**, high while connected. Pair the module in Android, select it in Look4Sat and use the GS-232 rotator protocol. Replies and unfinished input are discarded on a detected disconnect; active manual control is stopped. Connect STATE if the controller must detect a lost Bluetooth connection; without STATE the UART does not report radio disconnects. The P4/C6 board has no native Bluetooth Classic radio, so an external module is required.

For a transparent **UART radio / AUX** link, select an existing G5500 HUD device, baud and poll interval. Optional `aux` reads the radio's readiness output; `readyHigh:true` means HIGH permits transmission, while LOW/BUSY holds queued frames. Set `readyHigh:false` for the opposite polarity. Frames use bounded queues and settling between chunks; they are not transmitted while the bridge reports busy. RS-485 additionally uses `de` to control a half-duplex transceiver.

For **Modbus token HUD**, select the existing G5500 HUD device and set its controller address, this HUD's token address, the first HUD address and HUD count (1–4). Give each panel a distinct token address in that contiguous range. Controller addresses must be 1–247 and outside the HUD range. All bus participants must agree on the range and line settings; the normal line is 115200, even parity, one stop bit. For a local rotator, choose **Modbus controller**, its device and controller address. This uses the donor's register/mailbox, token, acknowledgement and recovery protocol; it is not a generic Modbus motor profile. Wire A/B, GND, DE and termination for the actual RS-485 transceivers. Optional AUX readiness is also supported on this bus.

## Home Assistant and N1MM

Configure the MQTT broker and a stable unique **Node ID**, then enable **Home Assistant discovery** in Network and restart. Home Assistant's MQTT integration discovers each configured USC device separately, with telemetry, availability and applicable controls: rotator targets/modes/speeds/presets/STOP, tuner tune/mode/antenna/bypass and matrix routes/GND. External target confirmation and motion protection still apply. Removed devices have their retained discovery entries cleared. See [Home Assistant MQTT discovery](https://www.home-assistant.io/integrations/mqtt/).

Discovery uses `homeassistant/<component>/usc_<node>/<device>_<entity>/config`; states use `usc/<node>/ha/<device>/state` and commands `usc/<node>/ha/<device>/set/<operation>`. Availability is `usc/<node>/availability`. Use broker access controls for this node. Retained commands and commands waiting over one second are discarded. Discovery can be disabled without disabling other MQTT peers.

To send position reports, choose **Position report device**, **N1MM report IP**, UDP port (default 12040) and interval (200–60000 ms, default 1000). This destination is independent of incoming logger listeners. Only fresh connected position is reported, in the donor format `name@heading`, with heading in tenths of a degree. An empty report IP disables sending.

## Firmware updates

Open **Network → Firmware updates**. Stop motion, tuning and RF transmission before installing. A busy device or active RF interlock prevents acquisition of the update session. All installers use the inactive OTA application slot, validate the ESP32-P4 image and restart after success; saved USC settings remain in place.

- **GitHub Releases:** leave the repository empty until USC releases are published, then enter `owner/repository` and the exact P4 BIN asset name. Save the source, check the latest release, select its image and install. The default asset is `universal_shack_controller-jc4880p4.bin`. GitHub's SHA-256 digest is used when supplied; this is not the donor's signed-manifest format.
- **URL:** enter an HTTP(S) application BIN URL and, when available, its SHA-256. HTTPS uses certificate validation; HTTPS-to-HTTP redirects are refused. A supplied digest must match before activation.
- **ArduinoOTA:** set a temporary password of at least eight characters and enable the ten-minute window. Use the current [Espressif espota.py](https://github.com/espressif/arduino-esp32/blob/master/tools/espota.py), which supports SHA-256/PBKDF2 authentication: `python3 espota.py -i CONTROLLER_IP -p 3232 -a 'YOUR_PASSWORD' -f universal_shack_controller-jc4880p4.bin`. Firmware upload is supported; filesystem upload is not. Disable the window after use or let it expire.
- **File/USB:** authenticated `/api/v1/ota` and [framed USB OTA](usb-api.md) remain available.

For release preparation, run `python3 tools/package_firmware.py --output /path/to/release` after building committed sources. It copies the application as the expected asset and writes its `.sha256` and `manifest.json`. `--allow-dirty` is for a local development candidate. Publish these files in the selected repository's release; configure that repository on the controller afterwards. The tool does not publish anything.
