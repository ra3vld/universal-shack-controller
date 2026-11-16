# USB control API

[Русская версия](usb-api.ru.md) · [API](api.md) · [Home](../README.md)

Connect the ESP32-P4 USB Serial/JTAG connector. Linux normally exposes `/dev/ttyACM0`; Windows uses a COM port. USB works without Wi-Fi or MQTT. Install `pyserial` for the computer tool:

```sh
python3 -m pip install pyserial
python3 tools/usb_api.py --port /dev/ttyACM0 GET /api/v1/state
python3 tools/usb_api.py --port /dev/ttyACM0 GET /api/v1/config
python3 tools/usb_api.py --port /dev/ttyACM0 GET /api/v1/wifi
```

The tool asserts DTR to mark the USB host ready, leaves RTS inactive and does not generate a reset pulse. Use one USB client at a time. USB is a trusted physical maintenance interface; HTTP bearer authentication is not required on this connector. Configuration reads redact secrets, as HTTP does. Keep credentials in a private body file instead of a shell argument.

## Available operations

All device commands, command results, configuration staging/confirmation/rollback, device removal previews, widget/settings catalogs, persistent device settings, page selection and native rotator endpoints use the same application handlers and validation as the [HTTP API](api.md). Read the current epoch and controller time before a command. `accepted` means acceptance, not completed movement. `confirm` executes a rotator's pending external target; STOP remains a separate command.

USB also supports `/api/v1/wifi`, `/api/v1/performance`, `/api/v1/touch`, `/api/v1/page`, `/api/v1/restart`, `/api/v1/frame`, `/api/v1/frame?base=N`, `/api/v1/screen` and `/api/v1/ota`. Native Wi-Fi/MQTT setup, discovery, GPIO assignment and button binding can be operated through the screen and touch endpoints. Network settings can also be changed in a complete configuration, staged, confirmed and applied by restart while USB remains connected.

```sh
python3 tools/usb_api.py POST /api/v1/touch --json '{"x":250,"y":364,"down":true,"healthy":true}'
python3 tools/usb_api.py POST /api/v1/touch --json '{"x":250,"y":364,"down":false,"healthy":true}'
python3 tools/usb_api.py GET /api/v1/frame --output screen.usf
python3 tools/usb_api.py POST /api/v1/config/stage --body-file stage.json
python3 tools/usb_api.py POST /api/v1/config/confirm --json '{"revision":12}'
python3 tools/usb_api.py POST /api/v1/restart --json '{}'
python3 tools/usb_api.py POST /api/v1/ota --upload universal_shack_controller.bin
```

Use the revision returned by staging, rather than copying the example value. `stage.json` contains `expectedRevision` and the complete `config` object. Omitted secret fields retain their previous values; an explicit empty string clears one. Configuration is saved only after confirmation. Updating uses the inactive OTA partition, checks the supplied SHA-256 and validates the ESP image before selecting it. Interrupted or rejected uploads do not select that partition. A successful update restarts the board.

For live viewing, repeatedly request `/frame`, optionally with its saved keyframe sequence. USB carries finite framed responses; `/frame/stream` is the HTTP streaming endpoint. Encoding and USB writes run at priority 2 on core 0, outside the display/control lock. Read a response completely before issuing another request. Use a persistent `UsbClient` instance for repeated touches and frames.

## Wire format

115200, 8N1 is the tool's serial setting; the USB Serial/JTAG endpoint does not use UART baud timing. Each request is UTF-8, prefixed by `@USC ` and terminated by LF (CRLF is accepted):

```json
{"v":1,"id":"client-1","method":"GET","path":"/api/v1/state"}
```

`id` is a nonempty string of at most 64 bytes. `method` is GET or POST. An optional `body` contains the usual JSON request object. The JSON body limit is 128 KiB; the complete header limit is 129 KiB. Each JSON string is limited to 65535 UTF-8 bytes by the application JSON library. Send request headers in chunks of at most 256 bytes with at least 2 ms between chunks; the provided client does this automatically to respect the bounded USB RX buffer. An incomplete header expires after two seconds without data; an oversized header is discarded through LF. No operation executes before a valid complete header is received.

Responses have the same prefix and LF, and contain `v`, `id`, HTTP-equivalent `status`, a JSON `body`, and `bytes`. If `bytes` is nonzero, exactly that many binary bytes follow, then one LF. The header includes their lowercase hexadecimal `sha256`. Validate both length and digest before using a frame. `/screen` returns RGB565 little-endian pixels; `/frame` returns the lossless USF1 format described in the [API](api.md).

For OTA, add `bytes` and `sha256` to a POST `/api/v1/ota` header, then wait for a status `100` response with `body.upload="ready"`. Send at most `body.chunkBytes` bytes (1024), then wait for each status `100` acknowledgement with the cumulative `body.received` count before sending more. After the final chunk, send LF and wait for the final success/error response. This flow control prevents USB RX overflow during flash erase/write. Binary uploads are accepted only for OTA and must fit the inactive application partition (transport ceiling 16 MiB). A two-second upload inactivity timeout aborts the update. The computer tool calculates the digest automatically. On opening it establishes a read-only state handshake and can repeat that handshake after an interrupted session; it never automatically retries a write.

Startup messages may precede the first response. After a valid USB request, ordinary ESP logs are suppressed until restart so they cannot corrupt binary packets. Ignore lines without the prefix while establishing a session. Framing errors use an empty response ID. On timeout or integrity failure, reconnect and read state before deciding whether to repeat a write.
