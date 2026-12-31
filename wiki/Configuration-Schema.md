# Configuration Schema — JSON & Action Specifications

Page configuration files are JSON documents that describe the 15-button grid for a single page. Parsing lives in [`ConfigManager.hpp`](../src/config/ConfigManager.hpp) (`parsePageJson`, `parseActionSequence`), and the data structures and the canonical action-string contract live in [`Actions.hpp`](../src/config/Actions.hpp).

## 1. Button Grid & Index Mapping

The display is a **3×5 grid** (3 rows × 5 columns) of 140 px buttons on an 800×480 panel (`UIConfig`, `DisplayManager`).

Button index is computed row-major: **`index = row * COLS + col`**, giving **indices `0..14`**. These indices are the **JSON object keys** of the `buttons` map.

```
Col:      0     1     2     3     4
       ┌─────┬─────┬─────┬─────┬─────┐
 Row 0 │  0  │  1  │  2  │  3  │  4  │
       ├─────┼─────┼─────┼─────┼─────┤
 Row 1 │  5  │  6  │  7  │  8  │  9  │
       ├─────┼─────┼─────┼─────┼─────┤
 Row 2 │ 10  │ 11  │ 12  │ 13  │ 14  │
       └─────┴─────┴─────┴─────┴─────┘
```

## 2. JSON Schema (Page Config)

Only keys actually read by `parsePageJson` are part of the contract. All are optional at the object level; an absent button index simply renders as an empty slot.

| Key | Type | Meaning |
|---|---|---|
| `buttons` | object (map) | maps button index `"0".."14"` → button object |
| `buttons.<id>.imageName` | string | icon **base name, no extension**; must pass `Storage::validateName`, and the firmware appends `.png` and looks the file up in `/icons/`. An invalid value is dropped and the button renders without an image; a valid name whose file is missing renders the key the same way, with a warning on the serial log |
| `buttons.<id>.backgroundColor` | string | optional background color shown on the button |
| `buttons.<id>.label` | string | optional text label shown on the button |
| `buttons.<id>.click` | array | sequence of plain action strings run on a click (`LV_EVENT_CLICKED`, i.e. every successful press and release, including after a long hold — not only a short tap) |

### Example page config

```json
{
  "buttons": {
    "0": {
      "imageName": "github",
      "label": "GitHub",
      "click": ["HID_KEY:CTRL+T", "TEXT:https://github.com", "DELAY:500"]
    },
    "1": {
      "imageName": "discord",
      "click": ["CMD:discord:mute"]
    },
    "3": {
      "backgroundColor": "#9802D3",
      "click": ["PAGE:2"]
    }
  }
}
```

Action strings that fail to parse are **dropped** with a warning (they do not abort the page).

## 3. Action-String Grammar

The canonical form is a single string **`namespace:action:args`**. Parsing splits on the **first** `:` only, so `args` may itself contain `:` (important for `TEXT` and plugin commands). Full rules are documented  in [`Actions.hpp`](../src/config/Actions.hpp) and implemented in `parseActionString`.

### Internal actions — consumed by the firmware

| Namespace | Format | Example | Result |
|---|---|---|---|
| `PAGE` | `PAGE:<id>` | `PAGE:2` | `PageAction` — switch page |
| `PROFILE` | `PROFILE:<name>` | `PROFILE:gaming` | `ProfileAction` — switch profile |

Only `PAGE` and `PROFILE` are executed internally (`isInternalAction`). There is **no ID clamp**: `PAGE:<id>` target existence is checked at load time, so an id that has no matching `<id>.json` in the profile simply fails to load.

### Local hardware actions — executed on the device's USB HID interfaces

| Namespace | Format | Example | Firmware effect |
|---|---|---|---|
| `HID_KEY` | `HID_KEY:<KEY>[+<KEY>...]` | `HID_KEY:CTRL+SHIFT+F2` | press combo ~10 ms, release all (`UsbManager::executeHidKey`) |
| `CONTROL_KEY` | `CONTROL_KEY:<NAME>` | `CONTROL_KEY:VOLUME_UP` | consumer-control press/release (`UsbManager::executeControlKey`) |
| `MOUSE_MOVE` | `MOUSE_MOVE:<x>,<y>[,<wheel>]` | `MOUSE_MOVE:-10,0` | relative mouse move (`UsbManager::executeMouseMove`) |
| `MOUSE_CLICK` | `MOUSE_CLICK:<LEFT\|RIGHT\|MIDDLE>[,<count>]` | `MOUSE_CLICK:LEFT,2` | click; count clamped `1..10` (`UsbManager::executeMouseClick`) |
| `DELAY` | `DELAY:<ms>` | `DELAY:300` | blocking delay (`UsbManager::executeDelay`) |
| `TEXT` | `TEXT:<text>` | `TEXT:Hello:World` | types text verbatim, `:`/`,` preserved (`UsbManager::executeText`) |

`HID_KEY` tokens resolve through [`keyMappings.hpp`](../src/config/keyMappings.hpp) (`getKeyValue`): single characters (typed as their ASCII value), special keys (`CTRL`, `SHIFT`, `ALT`, `GUI`, arrows, `ENTER`, `ESC`, `F1`–`F24`, keypad `KP_*`, etc.), falling back to consumer-control names.

### Host actions — transparent forwarding

| Namespace | Format | Example | Result |
|---|---|---|---|
| `CMD` | `CMD:<command>` | `CMD:obs:scene:Scene 1` | `CmdAction{args}` — forwarded to host as `obs:scene:Scene 1` (the `CMD:` prefix is stripped) |

When a button press produces such an action, the device sends an **`EVT_ACTION_TRIGGERED`** (`0xA0`) frame over the vendor pipe with the resolved command string (`UsbManager::executeCmd` — the `CMD:` prefix is stripped). The host app listens for `0xA0` device→host frames and dispatches them to its plugin layer; the event is unsolicited and never ACKed. Only `CMD:` actions are forwarded; any other namespace is dropped by the device at parse time. The host triggers internal actions over the wire with `CMD_SET_ACTIVE_PROFILE` and `CMD_SET_ACTIVE_PAGE` (see [USB-Protocol](USB-Protocol)).

### Summary table

| Namespace | Consumer |
|---|---|
| `PAGE`, `PROFILE` | firmware (internal) |
| `HID_KEY`, `CONTROL_KEY`, `MOUSE_MOVE`, `MOUSE_CLICK`, `DELAY`, `TEXT` | firmware USB HID (local) |
| `CMD` | forwarded to host via `EVT_ACTION_TRIGGERED` |
| *any other namespace* | dropped at parse time |

## 4. Malformed-String Behavior

`parseActionString` returns `std::nullopt` for malformed or unknown namespaces, which are silently dropped when encountered inside a page JSON `click`:

- empty string
- `PAGE:` with a negative id
- `PROFILE:` with an empty name
- `HID_KEY:` with no resolvable keys
- `CONTROL_KEY:` with an unknown name
- `MOUSE_CLICK:` with a button other than `LEFT`/`RIGHT`/`MIDDLE`
- any **unknown namespace** — only `CMD:` is forwarded to the host

(Over the wire, an unparseable `CMD_SET_ACTIVE_PAGE` payload is rejected with `ERR_UNKNOWN_ACTION` — see [USB-Protocol §6](USB-Protocol#6-error-codes).)

## 5. Validation (`parsePageJson`)

- `deserializeJson` must succeed.
- `root["buttons"]` must be a JSON object, else the page fails to load (`ConfigManager`).
- Button indices are parsed from keys via `atoi`, so non-numeric keys become `0` (be careful: use canonical `"0".."14"` keys).
- `imageName`, when present and non-empty, must pass `Storage::validateName` (not `.`/`..`, no `/`, `\` or control characters). A failing value is dropped with a warning and the button renders without an image; the page still uploads and loads. The display resolves `imageName` as `S:/icons/<imageName>.png`, so this check is what stops a page config from pointing LVGL at another file (`../../profiles/default/0`).
- Unparseable action entries are skipped; the rest of the page still loads.

## 6. Active State Is Runtime-Only

The active profile and page are not part of the page config schema and are never persisted to SD. After every boot (including after a firmware flash) `ConfigManager::begin` selects `default` or the first profile and its lowest page id. During a session the selection changes via host `CMD_SET_ACTIVE_PROFILE` / `CMD_SET_ACTIVE_PAGE`, internal `PAGE:` / `PROFILE:` actions, rename of the active profile (follows the new name), delete of the active profile (reselected `default`/first or blank), and delete of the displayed page (lowest remaining page or blank). A page upload repaints the displayed page when it is the target but does not change the selection. The wire contract is `CMD_GET_ACTIVE_STATE` / `RESP_ACTIVE_STATE` / `EVT_ACTIVE_STATE` in [USB-Protocol](USB-Protocol).
