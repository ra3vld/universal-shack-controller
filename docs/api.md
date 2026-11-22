# HTTP and USC/1 API

[Русская версия](api.ru.md) · [Home](../README.md)

The same application API is available without networking through the [USB control API](usb-api.md).

HTTP JSON uses `/api/v1`. Every POST requires `X-USC-Request: 1`. When configured, send `Authorization: Bearer <network.password>`. Browser requests must have a matching Origin/Host. API secrets are never returned by configuration reads.

| Method/path | Request / response |
|---|---|
| GET `/state` | Controller time `now`, boot, revision, trial, restartRequired, devices |
| GET `/wifi` | Station status: connected, connecting, scanning, trial, SSID, IP and error; no passwords |
| GET `/config` | Redacted versioned configuration |
| GET `/settings-catalog` | Typed settings by device: paths, groups, EN/RU labels, types and bounds |
| GET `/rotator/<id>/state` | Full local rotator settings, calibration/raw readings and experiment reports |
| POST `/device-settings` | `{device,expectedRevision,changes:{"dot.path":value}}`; validate and persist settings |
| GET `/display` | Brightness settings, sensor channel, revision and `state` with brightness, automatic, optional rawAdc and fault |
| POST `/display-settings` | `{expectedRevision,brightness}` or `{expectedRevision,automatic,manual,minimum,maximum,dark_adc,bright_adc,sensor}`; validated persistent display settings |
| POST `/brightness` | `{brightness,expectedRevision?}`; 5–100%, persists manual brightness and disables automatic mode |
| GET `/inputs` | Raw physical input readings and profile state |
| POST `/input-read` | `{channel:{device,channel}}`; normalized value and rawAdc, or 503 if unavailable |
| GET `/pinout/<driver>` | IC package and physical pin/channel map for pcf8575, pca9685, 74hc595 |
| POST `/config/propose-inputs` | `{expectedRevision,target,encoder?,joystick?,button?}`; input profile and proposed wiring |
| POST `/config/digital` | `{expectedRevision,config?,op?,profile?,index?,device?,signal?,binding?,target?,enabled?}`; digital-channel choices or edited draft, no apply |
| POST `/firmware-settings` | `{expectedRevision,repository,asset}`; save the release source, empty repository permitted |
| GET `/firmware` | P4 update state, progress, error, release metadata and ArduinoOTA window |
| POST `/firmware` | `{action:"check"}`, `{action:"update_url",url,sha256?}`, `{action:"arm",password}` or `{action:"disarm"}`; P4 update service |
| POST `/config/propose-device` | `{expectedRevision,options,pins?}`; validated wiring and candidate config, no apply |
| POST `/remote` | `{device,expectedRevision?,path,method,form?}`; bounded configured-controller HTTP proxy |
| GET `/catalog` | Widget types, dimensions, device kinds |
| POST `/command` | Device command; result and request ID |
| POST `/operation` | `{device,request}`; latest retained command result |
| POST `/config/preview-remove-device` | `{expectedRevision,device,config?}`; redacted draft with device and dependent bindings removed; does not apply changes |
| POST `/config/stage` | `{expectedRevision,config}`; validated trial configuration |
| POST `/config/confirm` | `{revision}`; persist the current trial |
| POST `/config/rollback` | `{}`; restore saved configuration |
| GET `/screen` | 800×480 little-endian RGB565 framebuffer |
| GET `/frame` | Latest lossless USF1 frame; `?base=<sequence>` enables keyframes/deltas |
| GET `/frame/stream` | Board and desktop: continuous USF1 packets with uint32 little-endian lengths |
| GET `/performance` | Board: frame count, controller time, render/presentation/encoding timings and frame size |
| POST `/touch` | `{x,y,down,healthy:true}`; web touch source |
| POST `/page` | `{index}`; selected display page |
| POST `/restart` | Board only; stop controls and restart |
| POST `/ota` | Board only; raw application BIN, no multipart envelope |
| POST `/rotator/<id>/<suffix>` | `{epoch,form:{...}}`; native G5500 runtime API |

The board performance response also reports `networkStackFree`, `displayStackFree` and `controlStackFree` in bytes, plus `freeInternal`, `minimumInternal`, `largestInternal` and `freePsram`.

`/frame` has a 20-byte header: ASCII `USF1`, uint16 width and height, uint32 sequence and controller sample time in milliseconds, uint8 codec, then three reserved zero bytes. Integers are little-endian. Codec 0 contains raw RGB565 pixels. Codec 1 uses uint16 tokens: the low 15 bits plus one give the pixel count; bit 15 set means repeat the following pixel, otherwise read that many literal pixels. Decoding must produce exactly width × height pixels. Frames are snapshots; keep at most one pending image request per viewer. The board sends images separately from command handling. The web viewer uses the continuous stream when available, otherwise requests up to 30 frames/s, and polls telemetry independently; the display task targets 30 frames/s.

`/frame/stream` returns `application/x-usc-frames`: each packet starts with a uint32 little-endian byte length, followed by that many USF1 bytes. The first packet is a keyframe; subsequent packets follow the same base rules below. Read across arbitrary HTTP/TCP boundaries, reject lengths outside 20–768020 bytes, and discard incomplete packets after disconnect. Reconnect with a new keyframe. The bounded network workers send the newest snapshot and skip obsolete samples when the connection is slow. LCD rendering and command processing run independently. Two workers allow a slow snapshot client alongside one live viewer. At most two image requests are admitted simultaneously; additional clients receive HTTP 503 and should retry with backoff. Frame encoding and sending use priority 2, below the HTTP dispatcher (5), display (4 on the other core) and controls (8). Frame loss is preferred to delaying local rendering or input. Snapshots are captured on demand when an image worker is ready, rather than at the LCD refresh rate. Single-image requests wait for a sample taken after their request. Four preallocated immutable snapshot buffers are reused only after all readers release them; if none is free, capture skips that sample without waiting. The legacy `/screen` response reads a snapshot directly without copying under the application lock.

For live viewing, request `/frame?base=0` for a keyframe and then `/frame?base=<keyframe-sequence>`. Codec 2 adds a uint32 keyframe sequence after the header, followed by the same RLE tokens encoding RGB565 XOR differences from that keyframe. Always apply a delta to the saved keyframe, not to the previous delta. Intermediate frames may be skipped. The server returns a new keyframe when the requested base is unavailable; refresh the saved base on codecs 0/1. While the picture changes, it renews keyframes after one second; unchanged pictures keep their base. A request without `base` returns a self-contained current frame. Validate dimensions, token counts, packet length and the base sequence before displaying.

`/performance` fields: `now` (ms), `frames` (completed presentations), `renderUs`, `renderMaxUs`, `lockWaitMaxUs`, `presentUs`, `encodeUs`, `frameBytes` (current stream packet), `image` (running ELF SHA-256). `imageWaitUs`, `imageSendUs` and `imageCompleteUs` measure the image queue, network send and request completion; `snapshotBuffers` gives the fixed pool size; `captureUs` measures its latest copy, and `skippedSnapshots` counts samples skipped when all buffers are retained by readers. `imageWorkers` reports the bounded sender count and `imageActive` the number serving requests. `imageStage` reports the most recent worker stage: 0 (idle), 1 (encoding), 2 (sending) or 3 (completing). `displayCore`, `imageCore`, `lcdFramebuffers`, `alignedDrawBuffers` and `lvglPpa` describe the active pipeline. Encoding runs in the image worker, outside the display task. Timings are microseconds; maxima cover the current boot. Measure actual frame rate as the difference in `frames` divided by the difference in `now` in seconds.

Read `/state` immediately before a command. Copy its device `epoch` **as a string** and form `expires` from the controller's `now`, not Unix time. The deadline may be at most 2000 ms ahead; uint32 millisecond wrap is supported.

```json
{"device":"rotor","request":"unique-request-id","owner":"browser-session","epoch":"18446744000000000001","expires":123950,"op":"target","a":90,"b":45}
```

`op`: `confirm`, `stop`, `target`, `jog`, `release`, `mode`, `preset`, `save_preset`, `speed`, `memory_tune`, `full_tune`, `bypass`, `antenna`, `route`, `disconnect`, `reset_fault`. Availability depends on the device. Angles are degrees; `speed.a` is 0…100 percent with `index` selecting the axis. Ports, presets and inputs are zero-based. For rotators the modes use the original enum; for tuners index 0=manual, 1=auto, 2=controlled.

Manual jog/release additionally require `gesture`, increasing nonzero `serial`, and a stable `owner`. Jog `a`/`b` are signed movement demand; optional boolean `absoluteSpeed:true` maps a swipe across the full configured drive-speed range instead of scaling the working speed. Set `leaseMs` between 50 and 1000, and `expires` no later than that lease. Renew while holding and release the same gesture on UP. Do not reuse a gesture after a context change. STOP is a separate immediate action. Network peers get a source-bound owner; `auto` is reserved for internal routing.

The exact same request is deduplicated; changing a retained request's arguments returns conflict. Normal requests are retained for 60 seconds, jog/release for 2 seconds. `accepted` means queued; it is not a physical completion acknowledgement. `/operation` follows local LDG/matrix progress and USC peer replies. If completion cannot be confirmed, it eventually becomes `unknown`. Legacy LDG transports explicitly report that they lack a correlated completion acknowledgement. G5500 successful target acceptance does not mean the antenna has reached its target; check position and busy state.

Settings submitted through `/device-settings` or the local native `/rotator/<id>/settings` alias are validated and saved in the confirmed USC configuration. Mutations require the current revision; native calls also require the device epoch. `save_preset` accepts optional `label` and persists the slot. Applying local autotune/coast results persists the resulting settings; storage failure restores the previous values. Active setup editing blocks conflicting commands. Old donor NVS records are not imported.

The remote proxy accepts only configured G5500/LDG HTTP peers and allowed `/api/` paths; it does not follow redirects. Remote drive settings remain on that controller. `/legacy` accepts `{device,input,expires}` with a bounded original logger command and returns its parser reply; enabled LAN listeners use the same guarded route.

## USC packets

UDP requires a configured source address/port and shared key. MQTT inputs are `usc/<receiver-node>/in/<sender-node>`; only configured MQTT peers are accepted and retained messages are rejected. Use broker ACLs. USC packets are versioned JSON:

```json
{"v":1,"type":"query"}
{"v":1,"type":"state","state":{"now":123450,"devices":[]}}
{"v":1,"type":"command","command":{"device":"rotor","request":"...","epoch":"...","expires":123950,"op":"stop"}}
{"v":1,"type":"operation","device":"rotor","request":"..."}
{"v":1,"type":"reply","reply":{"device":"rotor","request":"...","result":"success"}}
```

UDP adds top-level `key`. State is polled every 500 ms and becomes unavailable when its combined age reaches 1500 ms. Sequence numbers reject older samples within one epoch. Epoch changes invalidate old commands. Do not retry legacy tuning actions automatically after a lost transport response.

## OTA

Upload the board's application BIN to `/ota` with the POST/auth headers. The handler stops controls, writes the inactive OTA partition and asks ESP-IDF to validate the image before selecting it. It restarts after success. Bootloader rollback is enabled. The startup acknowledgement checks software initialization; it does not certify motor wiring, calibration or RF switching.

Examples and wiring: [inputs, integrations and updates](peripherals.md). The platform update service runs on P4; the desktop preview does not install images. Updates refuse active motion, tuning, unsafe local matrix radio evidence and unconfirmed configuration.

`POST /config/digital` edits a draft `config` (active configuration by default) without saving it. `op` is `choices` (default), `expander`, `button`, `move`, `remove`, `signal` or `bind`. Locate a button with `profile` and zero-based `index`, or a signal with `device`, `signal:"ptt"|"inhibit"` and `index`. `binding:{device,channel,inverted}` selects a channel; `device:"@gpio"` and a GPIO number in `channel` creates a direct GPIO binding. `target` selects the device when adding/moving a button; `enabled` enables a signal. The response contains `config`, `choices` with `used` flags, and available `actions` with parameter counts for `target`. Apply the draft through `/config/stage` and `/config/confirm`. `/config/propose-device` accepts `options.pttIo` and `options.inhibitIo`: `gpio`, `relay`, `newpcf` or an existing expander ID.

## Read a Shack Protocol tuner

For a configured `ldg_http` device, send `POST /api/v1/remote` with the usual USC POST headers and a body such as `{"device":"ldg","method":"GET","path":"/shack/v1/devices/tuner/state"}`. Replace `ldg` with the USC device ID. USC sends the protocol version and a fresh request ID, uses the configured peer credentials and checks the returned version, request ID and tuner ID. The response is the Shack Protocol envelope from LDGControl-IDF.
