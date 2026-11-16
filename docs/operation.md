# Operating the controller

[Русская версия](operation.ru.md) · [Home](../README.md)

## Browser dashboard

Open the controller address and select **Operate**. Each device starts with a full card, placed beside the others as the window permits. The screen viewer is optional. **Web widget layout** changes card order, size and function independently from **Display layout**. Add a card for a device, choose Full, Medium or Small, and save; multiple cards may control the same device.

For a small card choose a reading, action or status first, then its parameter or command. For example, add an EL reading, a STOP button, a tuner MEM TUNE button or ANT 2 with index 1. Indices start at zero. Remove redundant cards with ×. Status cards open the complete current device-fault list; the dashboard Errors button opens the same list.

A rotator card provides numeric AZ/EL targets, a dial, STOP, operating modes, pending-target confirmation, presets, speeds and held directions. Select its heading before using arrow keys; arrow keys in an input field edit that field. Release a held direction to stop it. Loss of focus, fresh telemetry or the control lease ends manual movement. The receiver's mode policy still governs external targets.

A tuner card provides MEM TUNE, FULL TUNE, BYPASS, antenna and mode selection. Medium cards retain antenna/mode controls. The chart keeps up to thirty minutes in the current browser tab; TX-only mode uses fresh known transmit state, or positive RF power when no TCI state is available. Band, mode and antenna changes appear as markers. Simulation is labelled SIM and animates power/SWR; tuning has a visible start, progression and completion.

Open a card's gear for grouped settings. Local changes save to the controller; remote drive settings save on their owning network controller. **Connection** edits only fields for the selected transport. Presets support names and persist across restarts. For a local rotor, calibration shows raw values and supports endpoints or a monotonic multipoint table. Measure the actual mechanics before confirming calibration. Autotune and coast measurement offer explicit Start, Cancel and Apply actions; choose the axis, travel and output limit before starting and inspect the report before applying it.

## Panel controls and editing

Tap **Settings → Edit device**, select a device and a settings group, change values and Save. Back changes the group; Cancel discards the draft. **Display brightness** saves immediately without restarting devices. On the dashboard, tap the error area of the bottom rail to open all current system/device errors.

Open **Settings → Layout** to select a page, add a widget and choose its device and function. Small widgets then ask for their reading or action. The widget editor changes position, dimensions, scale and command index; invalid overlap or out-of-field changes are rejected. Add another page or enlarge the field when it is full. Save applies the entire draft and opens the edited page; Cancel restores the prior layout.

A medium rotator has an AZ/EL selector, held direction buttons and a swipe over its reading for speed control. A medium tuner includes antenna and mode buttons. Values update from their own device; status widgets open the fault list. Drag a title, empty area or the bottom rail to pan the field.

When a rotator stops, its display settles for five seconds, then uses a two-second smoothing constant to reduce sensor jitter. Each device has its own filter. Motion control and limit checks continue using the unsmoothed sensor values.
