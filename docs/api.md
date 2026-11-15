# HTTP and USC/1 API

[Русская версия](api.ru.md) · [Home](../README.md)

HTTP JSON uses `/api/v1`. Every POST requires `X-USC-Request: 1`. When configured, send `Authorization: Bearer <network.password>`. Browser requests must have a matching Origin/Host. API secrets are never returned by configuration reads.

| Method/path | Request / response |
|---|---|
| GET `/state` | Controller time `now`, boot, revision, trial, restartRequired, devices |
| GET `/wifi` | Station status: connected, connecting, scanning, trial, SSID, IP and error; no passwords |
| GET `/config` | Redacted versioned configuration |
| GET `/catalog` | Widget types, dimensions, device kinds |
| POST `/command` | Device command; result and request ID |
| POST `/operation` | `{device,request}`; latest retained command result |
| POST `/config/stage` | `{expectedRevision,config}`; validated trial configuration |
| POST `/config/confirm` | `{revision}`; persist the current trial |
| POST `/config/rollback` | `{}`; restore saved configuration |
| GET `/screen` | 800×480 little-endian RGB565 framebuffer |
| POST `/touch` | `{x,y,down,healthy:true}`; web touch source |
| POST `/page` | `{index}`; selected display page |
| POST `/restart` | Board only; stop controls and restart |
| POST `/ota` | Board only; raw application BIN, no multipart envelope |
| POST `/rotator/<id>/<suffix>` | `{epoch,form:{...}}`; native G5500 runtime API |

Read `/state` immediately before a command. Copy its device `epoch` **as a string** and form `expires` from the controller's `now`, not Unix time. The deadline may be at most 2000 ms ahead; uint32 millisecond wrap is supported.

```json
{"device":"rotor","request":"unique-request-id","owner":"browser-session","epoch":"18446744000000000001","expires":123950,"op":"target","a":90,"b":45}
```

`op`: `stop`, `target`, `jog`, `release`, `mode`, `preset`, `save_preset`, `speed`, `memory_tune`, `full_tune`, `bypass`, `antenna`, `route`, `disconnect`, `reset_fault`. Availability depends on the device. Angles are degrees; `speed.a` is 0…100 percent with `index` selecting the axis. Ports, presets and inputs are zero-based. For rotators the modes use the original enum; for tuners index 0=manual, 1=auto, 2=controlled.

Manual jog/release additionally require `gesture`, increasing nonzero `serial`, and a stable `owner`. Jog `a`/`b` are signed movement demand. Set `leaseMs` between 50 and 1000, and `expires` no later than that lease. Renew while holding and release the same gesture on UP. Do not reuse a gesture after a context change. STOP is a separate immediate action. Network peers get a source-bound owner; `auto` is reserved for internal routing.

The exact same request is deduplicated; changing a retained request's arguments returns conflict. Normal requests are retained for 60 seconds, jog/release for 2 seconds. `accepted` means queued; it is not a physical completion acknowledgement. `/operation` follows local LDG/matrix progress and USC peer replies. If completion cannot be confirmed, it eventually becomes `unknown`. Legacy LDG transports explicitly report that they lack a correlated completion acknowledgement. G5500 successful target acceptance does not mean the antenna has reached its target; check position and busy state.

A native G5500 settings/preset API call changes runtime state only. For persistence put settings into the device's `settings` object and confirm the configuration; apply on restart. Native settings pages and an automatic migration of old NVS records are not provided.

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
