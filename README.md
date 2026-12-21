[![Contributors][contributors-shield]][contributors-url]
[![Forks][forks-shield]][forks-url]
[![Stargazers][stars-shield]][stars-url]
[![Issues][issues-shield]][issues-url]
[![project_license][license-shield]][license-url]

# UC8119 display driver

ESPHome component for e-paper segment displays with a UC8119 controller, reverse-engineered from the Shelly H&T Gen3. It drives the segments only: fonts, digits and layout are up to your configuration (see the [segment mapping](#complete-segment-mapping)).

> **Work in progress:** the register descriptions come from captures, not from a datasheet.

## Usage

```yaml
external_components:
  - source: github://oxynatOr/esphome-uc8119@main   # pin to a tag or commit for reproducible builds
    components: [uc8119]

i2c:
  sda: GPIO1
  scl: GPIO3

uc8119:
  id: epd
  address: 0x50
  reset_pin: GPIO7
  busy_pin: GPIO6          # BUSY_N, LOW = busy
  enable_pin: GPIO10       # optional display power gate
  ghost_clear_interval: 8h # 0 disables the time-based ghost clear
  full_update_every: 360   # 0 disables the count-based ghost clear
```

| Option | Default | Description |
|--------|---------|-------------|
| `address` | `0x50` | I2C address |
| `reset_pin` | required | Hardware reset, LOW = reset |
| `busy_pin` | required | BUSY_N, LOW = busy |
| `enable_pin` | none | Display supply, driven HIGH = on. Use `inverted: true` if your board switches it with LOW (the capture notes below call it `ENABLE_N`; the polarity is not confirmed) |
| `ghost_clear_interval` | `30min` | Time after which the next update is a full refresh. Counts only while the ESP is awake |
| `full_update_every` | `10` | Every n-th `commit()` that updates the display is a full refresh. The count is kept across deep sleep |

### Drawing

```yaml
interval:
  - interval: 1min
    then:
      - uc8119.clear:
      - uc8119.set_segment:
          segment: 38              # clock colon
      - uc8119.commit:             # refreshes only if something changed
```

| Action | Description |
|--------|-------------|
| `uc8119.set_segment` | Switches one segment: `segment` (0-135) and `state` (default `true`), both templatable |
| `uc8119.clear` | All segments off |
| `uc8119.commit` | Shows the drawn content, if it changed |
| `uc8119.refresh` | Refreshes even if nothing changed. `full` (default `false`, templatable) for a full refresh |
| `uc8119.request_ghost_clear` | Makes the next `commit` a full refresh |
| `uc8119.power_on`, `uc8119.power_off` | Switches the display on or off. The content stays visible |

`set_segment` and `clear` only change the framebuffer, nothing is visible until `commit` or `refresh`. For more complex drawing, such as digits, use the same functions in a lambda:

```yaml
- lambda: |-
    id(epd).clear();
    for (uint8_t segment : {23, 35})  // digit 1
      id(epd).set_segment(segment, true);
    id(epd).commit();
```

### Deep sleep

The display is switched off automatically before deep sleep and before a reboot: with `power_off()`, or with `deep_sleep_cmd()` on boards without an enable pin. This happens after all `on_shutdown` automations, so they can still draw. After deep sleep the next update then needs only a partial refresh.

```yaml
esphome:
  on_boot:
    then:
      - uc8119.clear:
      - uc8119.set_segment:
          segment: 38
      - uc8119.commit:

deep_sleep:
  run_duration: 30s
  sleep_duration: 10min
```

### Notes

- The driver talks I2C only. A failed I2C write or a BUSY timeout is logged, the component shows a warning, and `commit()` / `refresh()` return `false`. The sequence stops at the first error. The next call to either one resets the controller and retries with a full refresh; after two failures in a row `commit()` retries at most every 30 s (`refresh()` always tries).
- The framebuffer is kept across deep sleep. After a wake the framebuffer holds the content that is still visible, so call `clear()` first if you redraw everything. After a failed refresh, or after a software reset (OTA, watchdog, restart), the content of the panel is unknown, so the first update is a full refresh.
- Ghost clears run only as part of a `commit()`. If the content never changes, call `request_ghost_clear()` before `commit()` to force one.
- After `power_off()` `commit()` and `refresh()` do nothing until `power_on()` (or a reboot).
- The driver is set up before `on_boot` runs at its default priority, so `on_boot` lambdas can draw and `commit()`.
- A refresh blocks the main loop (about 0.9 s partial, 3.6 s full).

## UC8119 Register Map

Reverse-engineered from I2C logic analyzer captures using Sigrok. All transactions to address 0x50 are **write-only**; no read transactions were observed in the original firmware.

| Register | Name | Bytes | Description |
|----------|------|-------|-------------|
| 0x00 | PSR | 1 | Panel Setting (always 0x0F) |
| 0x01 | PWR | 2 | Power Setting (0x46, 0x46) |
| 0x02 | POF | 1 | Power OFF (0x03) |
| 0x03 | PFS | 1 | Mode select: 0x00=Clear, 0x06=Normal |
| 0x04 | PON | 0 | Power ON (command only, no data) |
| 0x07 | DSLP | 1 | Deep sleep (check code 0xA5, wake by hardware reset only) |
| 0x12 | DRF | 0 | Display Refresh trigger |
| 0x15 | VCOM | 3 | VCOM timing (0x00, 0x87, 0x00) |
| 0x18 | FB | 17+1 | Framebuffer (17 data bytes + 0x80 terminator) |
| 0x1C | OLDFB | 17+1 | Previous framebuffer (for diff updates) |
| 0x20 | LUTC | 15 | LUT VCOM |
| 0x23 | LUTWB | 15 | LUT White-to-Black |
| 0x24 | LUTBB | 15 | LUT Black-to-Black |
| 0x25 | LUT3 | 15 | LUT Extra |
| 0x26 | LUTBD | 15 | LUT Border |
| 0x30 | PLL | 1 | PLL Control (0x07) |

### Framebuffer Format

The framebuffer consists of 17 data bytes (136 bits) followed by a 0x80 terminator byte. Segment logic is **inverted**: 0=segment ON (black), 1=segment OFF (white).<br>

Bit numbering: <br>
Byte 0 Bit 7 = Segment 0 <br>
Byte 0 Bit 6 = Segment 1 <br>
etc. Of the 136 possible segments, 91 are connected to visible display elements; the remaining 45 bits are unused.

### BUSY_N Pin Timing

Measured from logic analyzer captures with correlation to GPIO6 (channel D7):

| Trigger | Duration | Notes |
|---------|----------|-------|
| DRF (Clear mode, PFS=0x00) | ~1870ms | Used during ghost clear |
| DRF (Normal mode, PFS=0x06) | ~874ms | Standard refresh |
| PON (0x04) | 17-68ms | Power-up delay |
| POF (0x02) | ~10ms | Power-down |

The original firmware polls BUSY (not timer-based delays), confirmed by I2C transaction gaps correlating exactly with BUSY LOW periods.

## Refresh Sequences

Four distinct refresh sequences were identified in the original firmware:

### Type A: Boot/Clear Sequence (~1870ms)

Used during initial power-up. Clears the display to a known state.

```
PON → wait_busy → PSR(0x0F) → PWR(0x46,0x46) → PLL(0x07)
→ PFS(0x00)                    ← Clear mode
→ LUTC(clear) → LUTWB(clear) → LUTBD(clear)   ← 3 LUTs only
→ FB(0x00..0x00, 0x80)        ← All segments ON (as captured from the stock firmware)
→ DRF → wait_busy(~1870ms)
→ POF(0x03) → wait_busy
```

> **Open point:** the driver currently sends `0xFF` (all segments OFF) in this phase, not `0x00` as captured. Both work on the Shelly H&T Gen3 so far; the stock-capture variant has not been compared on hardware.

### Type B: Full Refresh (~1870ms + 874ms × 2)

This driver runs the Type A clear first, then a white flash, then the content. Reduces ghosting.

```
Phase 0: Type A clear sequence (see above)

Phase 1 (white flash):
  PON → config → PFS(0x06) → VCOM(0x00,0x87,0x00)
  → 5 LUTs (LUTC, LUTWB, LUTBB, LUT3, LUTBD)
  → FB(0xFF..0xFF, 0x80)      ← All segments OFF
  → DRF → wait_busy(~874ms)

Phase 2 (content):
  → FB(content, 0x80)
  → DRF → wait_busy(~874ms)
  → POF(0x03)
```

### Type C: Partial Update (~874ms)

Standard content update without white flash. Used for normal operation.

```
PON → config → PFS(0x06) → VCOM → 5 LUTs
→ FB(content, 0x80)
→ DRF → wait_busy(~874ms)
→ POF(0x03)
```

### Type D: Wake + Restore

After hardware reset, writes both 0x1C (old FB) and 0x18 (new FB) for differential update. Allows the display to transition from its last known state to new content without a full refresh.

## LUT Tables

All LUT tables are 15 bytes each. Captured from the original firmware:

### Clear Mode (3 LUTs)

```
LUTC  (VCOM):      5E BC 01 9E 7C 01 00 00 00 00 00 00 00 00 00
LUTWB (White→Blk): 9E BC 01 5E 7C 01 00 00 00 00 00 00 00 00 00
LUTBD (Border):    9E 7C 01 5E BC 01 00 00 00 00 00 00 00 00 00
```

### Normal Mode (5 LUTs)

```
LUTC  (VCOM):      68 A8 01 81 00 01 41 00 01 00 00 00 00 00 00
LUTWB (White→Blk): 68 A8 01 41 00 01 41 00 01 00 00 00 00 00 00
LUTBB (Blk→Blk):  A8 A8 01 81 00 01 41 00 01 00 00 00 00 00 00
LUT3  (Extra):     68 68 01 81 00 01 41 00 01 00 00 00 00 00 00
LUTBD (Border):    68 A8 01 81 00 01 81 00 01 00 00 00 00 00 00
```

## UltraChip Family Comparison

Compared with UC8151c, UC8171c, UC8175c, UC8176c datasheets from public sources.

8 of 14 identified registers match the UC81xx EPD family exactly (PSR, PWR, PON, DRF, LUTs, PLL). UC8119-specific registers include 0x15 (VCOM timing), 0x18 (segment framebuffer instead of 0x10 DTM used in dot-matrix controllers), and 0x1C (old framebuffer).

Closest relative: **UC8175c** (80×160, B/W, designed for cards and small displays). The UC16xx series (UC1611s, UC1617w) does NOT match — completely different architecture, though the I2C address 0x50 matches the UC16xx default addressing scheme (A1=A0=GND).

## Complete Segment Mapping

Mapped by bit-scanning: setting one bit at a time in the framebuffer and photographing the display.

### Digit Positions (7-Segment: A=top, B=top-right, C=bot-right, D=bottom, E=bot-left, F=top-left, G=middle)

| Digit | Function | A | B | C | D | E | F | G |
|-------|----------|---|---|---|---|---|---|---|
| T1 | Clock tens hour | 12 | 26 | 32 | 28 | 19 | 17 | 29 |
| T2 | Clock ones hour | 13 | 23 | 35 | 37 | 36 | 24 | 34 |
| T3 | Clock tens min | 14 | 18 | 44 | 131 | 40 | 22 | 39 |
| T4 | Clock ones min | 8 | 7 | 9 | 11 | 30 | 15 | 10 |
| D1 | Temp tens | 41 | 129 | 128 | 43 | 21 | 20 | 42 |
| D2 | Temp ones | 95 | 91 | 92 | 94 | 96 | 127 | 93 |
| D3 | Temp decimal | 89 | 85 | 51 | 87 | 88 | 90 | 86 |
| H1 | Humi tens | 55 | 58 | 61 | 62 | 60 | 57 | 59 |
| H2 | Humi ones | 74 | 76 | 75 | 72 | 71 | 56 | 73 |
| UNIT | Temp unit (C/F) | 53 | 79 | 84 | 81 | 77 | 54 | 78 |

**Note:** D2-F (Bit 127) is in Byte 15, far from other D2 segments (Bytes 11-12). T3-D (Bit 131) and D1-B (Bit 129) are also in the upper byte range.

### Icons and Special Segments

| Segment | Bit | Description |
|---------|-----|-------------|
| BATT_5 | 0 | Battery frame (always on when battery shown) |
| BATT_4 | 1 | Battery bar 4 |
| BATT_3 | 2 | Battery bar 3 |
| BATT_2 | 3 | Battery bar 2 |
| BATT_1 | 4 | Battery bar 1 (lowest) |
| PFEIL | 5 | Arrow/triangle icon |
| SIG_1 | 6 | Signal bar 1 (smallest) |
| SIG_2 | 16 | Signal bar 2 |
| SIG_3 | 25 | Signal bar 3 |
| SIG_4 | 33 | Signal bar 4 (largest) |
| FROST | 27 | Snowflake icon |
| COLON | 38 | Clock colon (both dots) |
| BT | 45 | Bluetooth icon |
| GLOBE | 46 | Globe / WiFi icon |
| HEIZ | 47 | Heating (waves) icon |
| VENT | 48 | Ventilator / fan icon |
| KALEN | 49 | Calendar icon |
| DP | 50 | Decimal point (between D2 and D3) |
| GRAD | 52 | Degree symbol (°) |
| PROZENT | 83 | Percent symbol (%) |
| COL_MID | 130 | Middle colon dot (unused — creates unwanted 3rd dot) |

### Unused Bits

45 bits are not connected to visible segments, mostly in Bytes 8 and 12-15. These are reserved/unused COM/SEG lines in the UC8119 that have no corresponding LCD segment on this panel.

## I2C Analysis Methodology

### Tools Used

- **Sigrok + PulseView**: Logic analyzer capture and I2C decoding
- Custom scripts for flash dumps and timestamped serial boot logs (not part of this repository)

### Capture Setup

```
Logic Analyzer Channels:
  D1 = SCL (GPIO3)
  D3 = SDA (GPIO1)
  D7 = BUSY_N (GPIO6)
  D2 = RESET_N (GPIO7)
  D4 = ENABLE_N (GPIO10)

Decode: sigrok-cli -P i2c:scl=D1:sda=D3
```

### Key Finding: BUSY Pin Behavior

The BUSY pin goes LOW immediately after DRF (Display Refresh) command and returns HIGH when the refresh is complete. 
During RESET and deep sleep, the BUSY pin becomes high-impedance.

## Development

`docker/check.sh` runs the host test and the ESPHome builds in Docker (on Windows from Git Bash); CI runs the same script for every pull request. The host test runs the driver against a simulated display, so it does not replace a test on hardware. Toolchains are cached in the Docker volume `esphome-uc8119-cache`: the first run is slow, later runs are not.

## License

MIT, see [LICENSE](LICENSE).

[contributors-shield]: https://img.shields.io/github/contributors/oxynatOr/esphome-uc8119.svg?style=for-the-badge
[contributors-url]: https://github.com/oxynatOr/esphome-uc8119/graphs/contributors
[forks-shield]: https://img.shields.io/github/forks/oxynatOr/esphome-uc8119.svg?style=for-the-badge
[forks-url]: https://github.com/oxynatOr/esphome-uc8119/network/members
[stars-shield]: https://img.shields.io/github/stars/oxynatOr/esphome-uc8119.svg?style=for-the-badge
[stars-url]: https://github.com/oxynatOr/esphome-uc8119/stargazers
[issues-shield]: https://img.shields.io/github/issues/oxynatOr/esphome-uc8119.svg?style=for-the-badge
[issues-url]: https://github.com/oxynatOr/esphome-uc8119/issues
[license-shield]: https://img.shields.io/github/license/oxynatOr/esphome-uc8119.svg?style=for-the-badge
[license-url]: https://github.com/oxynatOr/esphome-uc8119/blob/main/LICENSE
