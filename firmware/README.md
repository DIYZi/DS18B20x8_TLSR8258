# DS18B20x8_TLSR8258 — Zigbee router, 8 × DS18B20 on one 1-Wire bus

Firmware for the Ebyte **E180-Z5812SP** module (Telink TLSR8258, 512K flash)
on the DIY&Zi **TLSR8258 DEV-board rev 1.2** (USB Type-C + CH340K, buttons
PC1/PC4, LEDs PB7 blue / PB6 green / PB5 red, SWS DIP switch, RST).

Base: slacky1965/template_tlsr8258_zigbee_end_device (Telink Zigbee SDK 3.6.8.6),
converted to a **router** (`-lzb_router`, `ROUTER=1`, PM/deep-sleep off).

Release `v1.0.37` (ZCL Basic swBuildId `v1.0.37`, dateCode `20261227`),
Zigbee model `DS18B20x8_TLSR8258`, vendor `DIY&Zi`.

## Hardware wiring

| Signal | Module pin | Board header |
|--------|-----------|--------------|
| 1-Wire data | PC0 (pin 12) | H1-5 |
| +3.3 V      | VCC (pin 13) | H2-1 (V3.3) |
| GND         | GND (pin 14) | H1-2 / H2-2 |

* 4.7 kOhm pull-up between **data (PC0)** and **+3.3 V** — required.
* 3-wire power to the sensors (parasitic power does not work with 8 devices).
* Up to 8 DS18B20 in parallel on the same data line (unique 64-bit ROM each).

## Zigbee layout

* **Endpoint 1** — Basic (manufacturer `DIY&Zi`, model `DS18B20x8_TLSR8258`,
  swBuildId `v1.0.37`, dateCode `20261227`), OTA client cluster `0x0019`.
* **Paired endpoints**, one pair per sensor slot:
  `EP1` temperature of sensor 1, `EP2` its "ID reset" switch,
  `EP3` temperature of sensor 2, `EP4` switch, … `EP15` temperature of
  sensor 8, `EP16` switch.
* Temperature endpoints — Temperature Measurement (`0x0402`), `measuredValue`
  = 0.01 °C (int16). No sensor in the slot → `-273.15` (`0x8000` is never sent).
* Custom cluster `0xFC00`, attribute `0x0000` (char string) — the sensor ROM
  code as text, e.g. `28-49-78-49-F6-FE-3C-D9`. An empty slot reports the
  placeholder `28-00-00-00-00-00-00-00`. Pushed right after join and after the
  ROM table changes.
* Switch endpoints — On/Off cluster (`0x0006`): writing `ON` starts learning of
  a new sensor into this slot (and the switch turns back `OFF` automatically);
  the state is reported to the coordinator. Switches have **no** bind/reporting
  configuration.
* Reporting is configured only for the 8 temperature endpoints (cluster
  `0x0402`, attr `measuredValue`): **min 30 s, max 3600 s, change 100** (1 °C).
  The converter (`zigbee2mqtt/ds18b20x8.js`) sets this in `configure`. Firmware
  clamps `minReportInt` to 2 s (one 1-Wire cycle is ~0.9 s and values refresh
  every 2 s), so even a manually lowered interval is safe.
* `msTemperatureMeasurement` reporting is done by the SDK ZCL reporting; the
  firmware also has a local change/60 s report path (`TEMP_REPORT_MIN_CHANGE 50`)
  that is resynced by `app_temp_resync()`.

## Buttons and LEDs

| Action | Feedback | Result (on release) |
|--------|----------|---------------------|
| PC1 (VK_SW1) short click | blue LED blinks | forced one-shot report of all 8 temperatures |
| PC1 hold 5 s | blue LED lights, then turns off | rejoin (or network steering if not joined) |
| PC4 (VK_SW2) hold 5 s | green LED lights, then turns off | factory reset |
| PC4 hold 10 s | red LED lights, then turns off | clear all sensor slot IDs (NV table emptied) |

* Blue LED also flashes 40 ms on every report sent to the network and blinks
  200 ms / 200 ms while the device is not joined.
* Slot learning: the ROM table is discovered with the standard 1-Wire Search
  ROM; use the `ID reset N` switch to bind the next new sensor to slot N
  (or clear the table with PC4 10 s and re-learn).

## Temperature calibration

* Per-sensor: Zigbee2MQTT → device → Settings (specific) →
  `temperature_offset_1…8`, range −5…+5 °C, step 0.01 (stored in Z2M device
  options, applied in the external converter).
* Global: `reference_temperature` ("Calibrate all to reference") — enter the
  reference thermometer value with 0.01 °C resolution and all 8 offsets are
  recalculated at once.
* The firmware also implements a ZCL attribute `0xF001` (int16, 0.01 °C,
  NV-stored per slot), but it stays 0 — calibration lives in Z2M options.

## OTA

* Build produces `6565-0208-<fileVersion>-ds18b20x8_zr.zigbee`
  (manufacturer code `0x6565` = DIY&Zi, image type `0x0208`,
  fileVersion = `FILE_VERSION`).
* Flash over the air from Zigbee2MQTT (device → OTA tab, or
  `bridge/request/device/ota_update/update` with the file/hex payload or URL).
  `OTA_IMAGE_MAX_DATA_SIZE` is 48 bytes → ~3600 chunks, about 15 minutes.
* **Bump `APP_BUILD` in `src/include/version_cfg.h` and always do a clean
  build (`rm -rf out && make`)** — `FILE_VERSION` is placed in
  `cstartup_8258.S`, and an incremental build keeps the old version in the
  `.bin` (the OTA image version would not change).
* Wired flashing: Telink Burning EVK (BDT 1.3.0: `bdt 8258 wf 0x00 -i file.bin`,
  then `bdt 8258 rst`) or `tools/TlsrPgm.py` over the CH340K port.

## Releases

Every firmware release is published on GitHub as a Release with two assets:
* `ds18b20x8_zr_Vx.y.zz.bin` — raw image (wired flashing)
* `6565-0208-<fileVersion>-ds18b20x8_zr.zigbee` — OTA image

Publishing a new release:
1. bump `APP_BUILD` in `src/include/version_cfg.h`
2. clean build: `rm -rf out *.zigbee && make`
3. copy the `.bin` and the `.zigbee` into `files/`, commit and push
4. `gh release create v1.0.xx --title v1.0.xx --notes "<changelog>" files/ds18b20x8_zr_V1.0.xx.bin files/6565-...zigbee`

## Build

```bash
# TC32 toolchain (tc32) and GNU make are expected at ~/telink/tc32, ~/telink/make
cd firmware
~/telink/make            # or: make -f makefile
```

Outputs:
* `ds18b20x8_zr_V1.0.xx.bin` — raw image, flash at address 0x0
* `6565-0208-xxxxxxxx-ds18b20x8_zr.zigbee` — OTA image

## Zigbee2MQTT

* `zigbee2mqtt/ds18b20x8.js` — external converter (reports, exposes, device
  options `temperature_offset_1…8` and `reference_temperature`,
  `configure` for temperature reporting, `ota: true`).
* `zigbee2mqtt/device_icons/ds18b20x8.png` — 512×512 PNG icon for Z2M
  frontend (`device_icons/ds18b20x8.png`).

## Code layout

* `src/app_ds18b20.c/.h` — 1-Wire bit-bang driver on PC0 (GPIO output-enable
  trick), broadcast Convert T, scratchpad read with CRC, slot ROM table in NV,
  state machine (convert every 2 s), slot offsets.
* `src/app_endpoint_cfg.c` — 16 endpoints (EP1/EP2 … EP15/EP16), Basic /
  Temperature / OnOff / custom ROM attributes, ROM strings, ROM reports.
* `src/app_on_off.c` — switch endpoints: `ID reset N` learning, auto-off,
  state reports.
* `src/app_main.c` — app task, report handler (`temp_report_handler`),
  LED indication (`led_indicator_task`), forced report.
* `src/app_button.c` — buttons PC1/PC4 (short click, 5 s / 10 s holds, LED
  feedback).
* `src/app_led.c/.h` — LEDs: blue PB7, green PB6, red PB5, one-shot signals.
* `tl_zigbee_sdk/zigbee/zcl/zcl.c` — `minReportInt` clamp.
* `src/include/version_cfg.h` — release, build, date code, model id.
