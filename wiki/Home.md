# Home

## What is LucydDeck?

**LucydDeck** is a compact 15-key streamer / creator deck. It is a standalone USB device that renders a grid of icon buttons on a touchscreen. When a button is pressed it performs a sequence of "actions": it can type keys, emit consumer-control (multimedia) codes, move/click the mouse, switch pages/profiles, or — most importantly for a host app — **relay plugin commands to the PC over a vendor HID pipe** so a host-side plugin layer (Discord, OBS, etc.) can act on them.

The on-device state is driven entirely by files on a microSD card:

- **Page configs** – JSON files describing the button grid for a given page.
- **Icon images** – PNG files rendered on buttons.
- **Profiles** – directories that group pages.

This repository is the **firmware only**. There is no bundled PC host; the host app is expected to:
1. Enumerate and open the device's **vendor HID interface** (report ID `0x06`).
2. Speak the packet protocol described in [USB-Protocol](USB-Protocol).
3. Upload page configs and icons via [File-Transfer-Protocol](File-Transfer-Protocol).
4. Receive `EVT_ACTION_TRIGGERED` events and execute host/plugin actions.

## Hardware Connection Specifications

| Property | Value | Source |
|---|---|---|
| Board | Waveshare ESP32-S3-Touch-LCD-4.3 | board variant `esp32s3`, `board = waveshare_esp32s3_touch_lcd_4_3` in `platformio.ini` |
| Top USB | **USB-Enhanced-Serial (CH343)** – programming / serial monitor only | board variant |
| Bottom USB | **Native USB (USB-OTG)** – carries the HID interfaces used by the protocol | board variant |
| USB Vendor ID (`USB_VID`) | `0x303A` (Espressif Systems) | board variant `pins_arduino.h` |
| USB Product ID (`USB_PID`) | `0x1001` | board variant `pins_arduino.h` |
| USB product string (`iProduct`) | `LucydDeck` | `platformio.ini`, `USB_PRODUCT` |
| Vendor HID usage page | `0xFF00`, Usage `0x01` | `USBHIDVendor` framework descriptor |
| Vendor HID report ID | `0x06` | `USBHID.h` (`HID_REPORT_ID_VENDOR`) |
| Vendor report size | 64 bytes on the wire (`0x06` Report ID + 63 data bytes) | `CustomHIDDevice` |
| Protocol payload per frame | 60 bytes (63-byte frame minus 3-byte header) | `CustomHIDDevice` |

### SD chip select and touch input

`SD_CS` is `4` in [`boards/waveshare_esp32s3_touch_lcd_4_3.json`](../boards/waveshare_esp32s3_touch_lcd_4_3.json). That value is the CH422G expander pin number the board uses for the card's real chip select (`Board::initExpander`), not a GPIO. `Storage::begin` passes it to `SD.begin(SD_CS)`, where the Arduino SD library treats it as raw GPIO4 — the GT911 touch interrupt (`INT`) pin — and reconfigures it as an output driven high, so an interrupt-driven touch path would never fire. Touch therefore **polls** the controller every LVGL tick in [`lvgl_v8_port.cpp`](../src/display/lvgl/lvgl_v8_port.cpp); this polling is intentional. Do not switch back to interrupt-driven touch until the SD chip-select / expander pin and GT911 `INT` are separated. Touch is single-touch: `touchpad_read` reads only the first point (`readPoints(&point, 1, 0)`), which is the existing behaviour.

## Composite USB Functionality

The native USB port presents a **composite device** with multiple HID interfaces plus a CDC serial interface (used for firmware logs):

| Interface | Purpose | Report / note |
|---|---|---|
| CDC (serial) | Debug logs over `Serial` (`Serial0` is UART `115200`) | not part of the protocol |
| HID Keyboard | `HID_KEY`, `TEXT` actions | report ID `0x01` |
| HID Consumer Control | `CONTROL_KEY` actions (volume, mute…) | report ID `0x04` |
| HID Mouse | `MOUSE_MOVE`, `MOUSE_CLICK` actions | report ID `0x02` |
| HID Vendor tube | **LucydDeck cmd protocol** | report ID `0x06`, see [USB-Protocol](USB-Protocol) |

A host app that only cares about config management / plugin events needs **only** the vendor HID interface. It must not open the keyboard / mouse / consumer interfaces (those are OS-consumed for local action execution).

### Device name on the USB bus

The deck advertises the product string `LucydDeck` (`iProduct`, string index 2), set at build time by
`USB_PRODUCT` in `platformio.ini`. The hosts read different strings:

| Host | String the app sees | Where it comes from |
|---|---|---|
| Linux | `LucydDeck` | hidapi reads udev's `product` attribute of the USB device, which is `iProduct` |
| Windows | `TinyUSB HID` | hidapi calls `HidD_GetProductString`, which for a composite interface is the interface's `iInterface` |

Arduino-ESP32 hardcodes every HID interface's `iInterface` to `TinyUSB HID` and exposes no setter
(the request to add one, [arduino-esp32#11394](https://github.com/espressif/arduino-esp32/issues/11394), is
still open). This is unchanged on the 3.3.13 core used since #26: `libraries/USB/src/USBHID.cpp` still
calls `tinyusb_add_string_descriptor("TinyUSB HID")` and `USBHID.h` still has no setter, so Windows cannot
be renamed from this firmware without patching the core. `iProduct` remains set at compile time by
`USB_PRODUCT`, and hardware on 3.3.13 still reports `iProduct = LucydDeck` on Linux. A host app that wants
one name on both platforms labels the device by VID/PID rather than by the product string. The full
evidence is in [USB product and interface strings](../docs/research/usb-product-strings.md).

## Firmware Build Constants (returned over the wire)

Defined in `platformio.ini` under `[common]`:

| Macro | Value | Returned by |
|---|---|---|
| `FW_VERSION (extra_script)` | `vX.X.X` | `RESP_DEVICE_INFO.fw_version` |
| `BOARD_NAME` | `WAVESHARE_ESP32_S3_TOUCH_LCD_4_3` | `RESP_DEVICE_INFO.board` |
| `PROTOCOL_VERSION` | `1` | `RESP_DEVICE_INFO.protocol_version` |

`RESP_DEVICE_INFO` is the JSON object returned by `CMD_GET_DEVICE_INFO`; it also carries `free_space_kb` (SD card free space in KiB, computed at runtime rather than a build constant).

## Documentation Map

| Page | Contents |
|---|---|
| [**USB-Protocol**](USB-Protocol) | 64-byte report anatomy, directional opcode tables, sequence numbering, M-bit end-of-message, error codes, request/response framing |
| [**File-Transfer-Protocol**](File-Transfer-Protocol) | `CMD_FILE_START` → `CMD_FILE_CHUNK` → `CMD_FILE_END` workflow, target identities, CRC32, atomic `.tmp` staging |
| [**Configuration-Schema**](Configuration-Schema) | Page JSON schema (3×5 grid, keys `0..14`), button properties, action-string grammar |
| [**Storage-Structure**](Storage-Structure) | SD card directory layout, `<id>.json` page naming, profile operations, boot-time provisioning |
| [**Releasing**](Releasing) | a merged change through to an installable release: release-please, the release workflow, the first manifest-bearing release, verification |
| [**Firmware-Manifest**](Firmware-Manifest) | `firmware.json`: every field, the `max_app_8MB` app slot and its 8064 KiB limit, every refusal on either side |

## Quick Start (Host App Checklist)

1. Open vendor HID usage page `0xFF00`, report ID `0x06`; incoming/outgoing reports are 64 bytes.
2. Send `CMD_RESET_SEQUENCE` with any sequence and expect `RESP_ACK`, so the device clears any stale host baseline. Firmware without the command answers `ERR_UNKNOWN_COMMAND`; if it answers `ERR_SEQUENCE`, it predates the command and is already out of step, so replug it. Then send `CMD_PING` and expect `RESP_ACK`. To read the firmware version, send `CMD_GET_DEVICE_INFO` and parse the `RESP_DEVICE_INFO` JSON payload. (Sequence doesn't matter on the very first frame or on the reset.)
3. Send `CMD_GET_PROFILES_LIST` / `CMD_GET_IMAGES_LIST` to reconcile hashes.
4. Create profiles with `CMD_PROFILE_CREATE`, then upload page configs and icons with the file-transfer flow.
5. Switch profile / page with `CMD_SET_ACTIVE_PROFILE` (`<name>`) and `CMD_SET_ACTIVE_PAGE` (`<id>`), and listen for `EVT_ACTION_TRIGGERED` when the user presses buttons.
6. Read which profile and page the deck is showing with `CMD_GET_ACTIVE_STATE` (`RESP_ACTIVE_STATE`, `{ "profile": ..., "page": ... | null }`) after connecting or refreshing, and listen for `EVT_ACTIVE_STATE` to follow changes live. Active state is runtime-only and not persisted across reboot.
