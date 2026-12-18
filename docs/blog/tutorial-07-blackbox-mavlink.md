---
title: "rkfpv Tutorial 7: Blackbox and MAVLink"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 7
---

# rkfpv Tutorial 7: Blackbox and MAVLink

The air unit can talk to the flight controller in two ways:

- **MAVLink** on UART3: two-way telemetry. It feeds the OSD and goes over the radio to the ground station.
- **Betaflight blackbox** on UART4: the board saves the FC's blackbox log next to each recording, for Gyroflow and tuning. It also decodes the log for the OSD's battery and flight mode.

Why the blackbox? My flight controller has only two UARTs: one for the ELRS receiver, one for the blackbox. Nothing left for MAVLink. So I let the air unit read the blackbox instead, and that gives me volts, RSSI and flight mode on the OSD with the wire I already had.

You can use either one, or both.

**You will need**

- a flight controller with a free UART (one per connection)
- a soldering iron and thin wire
- the configurator (part 2), and `adb` for the self-test

**You will learn**

- which pins to use on the Pico Mini
- MAVLink telemetry, and the radio-command switch
- the Betaflight blackbox, with a loopback self-test first
- how the blackbox feeds the OSD and starts recordings

## Wiring

All signal pins are **3.3 V**. Pin numbers count from pin 1 = VBUS next to the USB port, down one side and up the other. **Check against the GPIO names on Luckfox's pinout before you solder.**

| Connection | Board pin (Pico Mini) | Connect to |
|---|---|---|
| MAVLink TX | **pin 12** (UART3 TX, GPIO1_D0) | FC UART **RX** |
| MAVLink RX | **pin 13** (UART3 RX, GPIO1_D1) | FC UART **TX** |
| Blackbox RX | **pin 10** (UART4 RX, GPIO1_C4) | FC TX of the blackbox UART |
| GND | pin 2 or 21 | FC GND |

The blackbox needs only **one signal wire** (FC TX → board RX), plus ground.

![Pico Mini header with UART3, UART4 and GND marked](/img/tutorial/07-pins.jpg)
<!-- SHOT 07-pins: close-up photo of the Mini header, pins 10, 12, 13 and GND labelled, wires to the FC -->

## MAVLink telemetry

**On the flight controller:** set a free UART to **MAVLink** at **115200**.

- **ArduPilot:** `SERIALn_PROTOCOL = 2` (MAVLink2), `SERIALn_BAUD = 115`.
- **INAV / Betaflight:** Ports tab, telemetry on that UART = MAVLink, 115200.

**On the air unit (Telemetry tab):**

| Setting | Default | What it does |
|---|---|---|
| `telemetry_enabled` | true | MAVLink over the radio to the ground station |
| `baud` | 115200 | the FC UART's baud rate; must match the FC |
| `mav_request_hz` | 2 | asks ArduPilot / PX4 for battery and RC messages for the OSD (they only send them when asked) |
| `remote_enabled` | **false** | `fpv` commands from the ground station over the radio (see below) |

`telemetry_enabled` and `baud` are **link** settings: set the ground station to match.

![Telemetry tab](/img/tutorial/07-telemetry.png)
<!-- SHOT 07-telemetry: Telemetry tab with telemetry_enabled true, baud 115200, remote_enabled false and its description -->

### Radio commands (`remote_enabled`)

With `remote_enabled = true` you can change settings from the ground (`gs/fpv_air.py` on a Linux ground station). It's **off by default** on purpose: the images ship OpenIPC's **public** default key, so anyone in range could send commands too. Turning it on with the default key shows a warning.

Even when it's on, only harmless commands go over the radio: `get`, `status`, `log`, `set`, `restart`, `version`, DVR start / stop, and status queries. Formatting, deleting, IQ installs and self-tests are always refused. **Only turn it on with your own key pair** (part 3).

MSP (Betaflight / INAV over MSP) isn't supported yet.

## Betaflight blackbox

### Step 1: loopback self-test (no FC needed)

Do this first, before you blame the wiring or the FC. Jumper **pins 10 and 11** (UART4 RX and TX, right next to each other), board on USB:

```sh
adb shell fpv blackbox selftest
```

The board sends Betaflight-style logs out of TX, reads them back on RX and compares byte by byte, at 1, 1.5 and 2 Mbaud. Every speed should say **pass**. If a high one fails, use the highest that passed as `blackbox_baud`. **Take the jumper off afterwards.**

The self-test only runs over the USB cable, not from the web page or the hotspot.

### Step 2: Betaflight

The [Betaflight blackbox docs](https://betaflight.com/docs/wiki) cover the details. What matters for rkfpv:

1. **Ports tab:** a free UART set to **Blackbox logging**, same baud as `blackbox_baud` (default 1500000). Don't enable MSP on it too.
2. **Blackbox tab:** Logging device = **Serial port** (`blackbox_device = SERIAL`). Sample rate 1–2 kHz, e.g. `blackbox_sample_rate = 1/4` with an 8 kHz gyro.
3. **CLI:** `set blackbox_mode = NORMAL` (log only while armed). With `ALWAYS` the FC sends the log header at power-up, before the board has booted, and that whole log is lost.
4. **For the OSD, log Battery and RSSI**: `set blackbox_disable_bat = OFF`, `set blackbox_disable_rssi = OFF`, then `save`. I got caught here: my logs only had gyro and acc, so the OSD had no volts until I turned these on.

![Betaflight Ports and Blackbox tabs](/img/tutorial/07-betaflight.png)
<!-- SHOT 07-betaflight: Betaflight Configurator: Ports tab with the UART set to Blackbox logging at 1500000, and the Blackbox tab with Serial port selected -->

### Step 3: rkfpv

In the DVR tab, or:

```sh
fpv set blackbox 1 blackbox_baud 1500000
fpv set dvr 1                 # .bbl files are saved only while recording
fpv restart video
```

| Setting | Default | What it does |
|---|---|---|
| `blackbox` | 0 | read the blackbox; save it as `rec_SSSS_NN.bbl` next to the recording |
| `blackbox_baud` | 1500000 | same as the FC's blackbox UART |
| `blackbox_osd` | 1 | feed the OSD from the log: voltage, current, mAh, RSSI, flight mode |

![Blackbox settings in the DVR tab](/img/tutorial/07-blackbox-settings.png)
<!-- SHOT 07-blackbox-settings: DVR tab, blackbox = 1, blackbox_baud 1500000, blackbox_osd 1; file list showing a .mp4 with its .bbl -->

### What happens in flight

- **Every arm starts a new recording file.** One flight = one `.mp4` + one `.bbl` + one `.sync` (the log's time offset in the video, for Gyroflow).
- With `dvr_trigger = arm` (part 5), it records only while armed, plus `dvr_arm_tail` seconds.
- The log is flushed to the card every 2 seconds, so a power cut loses about 2 s at most.
- No recording running (no card, DVR off) = **no `.bbl` saved**. The OSD part still works.

`fpv blackbox status` shows `logging` while armed. After disarming, a `.bbl` with the recording's name shows up in the DVR tab. Open it in Blackbox Explorer to check.

### Blackbox as OSD telemetry

With `blackbox_osd = 1` the board decodes the log as it comes in and sends voltage, current, mAh, RSSI and flight mode to the OSD five times a second. No extra wire, and **no card needed**: on a Mini B without a TF card the OSD still works.

I've flown this on my real FC: the OSD showed 7.2V, LQ and STABILIZE / ARMED.

Two things to know:

- Data is there **only while armed** (`blackbox_mode = NORMAL`). Disarmed, the OSD shows **NO FC DATA**.
- mAh is counted by the board from the current, and starts at 0 at every arm.

If MAVLink on UART3 also feeds the OSD, set `blackbox_osd 0` so they don't fight.

### Gyroflow

Drop the `.mp4` and its `.bbl` into [Gyroflow](https://gyroflow.xyz/). Use `offset_ms` from the `.sync` file as the starting offset, then let Gyroflow's auto-sync fine-tune it. Gyroflow also needs a lens profile for your camera.

## Checklist

- [ ] Wires on pins 10 / 12 / 13 and GND checked against the pinout
- [ ] MAVLink: FC UART at 115200, OSD shows FC data
- [ ] `remote_enabled` left off (or on only with your own key)
- [ ] Blackbox: self-test passes, Betaflight on Serial + `NORMAL` + Battery / RSSI logged, `blackbox 1`, `dvr 1`
- [ ] After a test arm: `.bbl` next to the recording

**Next:** [Part 8: WiFi hotspot mode](tutorial-08-wifi-hotspot.md)
