# TurnPuck 🎲🔴🟢🟡🔵

Wireless, battery-powered tabletop buttons for board game nights. Slap your button to end your turn—the next player's puck lights up and plays a gentle chime.

Built with **Seeed Studio XIAO ESP32-S3** (or C3) and **ESP-NOW**, so there's **no Wi-Fi router, no phone app, and no hardcoded MAC addresses**. Just turn on 2 to 8 pucks at any table, tap them in turn order, and play.

---

## ✨ Features

- **Zero-config wireless (ESP-NOW):** Works at any house with <5ms latency—no Wi-Fi credentials required.
- **Tap-to-Order setup:** Turn on the pucks, tap them in clockwise (or custom) turn order, and start playing in 5 seconds. Re-order turns between rounds anytime.
- **Undo accidental presses:** Double-tap within 5 seconds of ending your turn to pull it back.
- **Pass for the round:** Long-press to sit out the rest of the round (great for *Terraforming Mars*, *Ark Nova*, *Brass*, etc.). Automatically resets when everyone passes.
- **Tactile & unobtrusive:** Smooth breathing LED glow + gentle musical chimes on a passive piezo buzzer.
- **Single firmware:** Flash the exact same sketch to every puck—just set `IS_HOST true` on one puck.

---

## 🎮 Controls & LED Guide

### Setup (Setting the Turn Order)
1. **Power on all pucks** — the Host boots directly into **Setup Mode** (all pucks blink fast).
2. **Tap each puck in turn order** (2–8 players) — each puck plays a rising chime and turns **solid ON** once registered.
3. **Hold the Host puck for 1.5s** and release — the game starts and Player 1's puck glows & chimes.

### During Gameplay

| Action | Who | Result |
|---|---|---|
| **Short press** | Active player | Ends turn → next player glows & chimes |
| **Double-tap** *(within 5s)* | Previous player | **Undo** — pulls the turn back |
| **Hold 1.5s** | Active player | **Pass for the round** (auto-resets when all pass) |
| **Hold 3.5s** | Host puck | Re-enter **Setup Mode** to set a new turn order |

### LED States

| Pattern | Meaning |
|---|---|
| Fast blink | Setup mode — waiting to be tapped |
| Solid ON | Setup mode — registered in turn order |
| Smooth breathing glow | **Your turn!** |
| Dim double-pulse every 3s | Passed for this round |
| Off | Waiting for your turn |

---

## 🛠️ Bill of Materials (Per Puck)

| Qty | Component | Notes |
|---|---|---|
| 1 | **Seeed Studio XIAO ESP32-S3** *(or ESP32-C3)* | Built-in LiPo charger + USB-C; includes snap-on Wi-Fi antenna |
| 1 | **60mm LED Arcade Button** | Red, Green, Yellow, Blue (or any color) |
| 1 | **5mm 3V LED** *(white or matching color)* | Replaces the stock 12V LED module inside the arcade button |
| 1 | **Passive Piezo Buzzer (3–5V)** | *Passive* (not active) so it can play soft musical tones |
| 1 | **47Ω–100Ω Resistor** | LED current limiter (~100Ω for Red/Yellow, ~47Ω for Blue/Green/White) |
| 1 | **100Ω Resistor** | Series resistor for the passive buzzer |
| 1 | **SPST Rocker Switch** *(for battery build)* | Disconnects battery between game nights |
| 1 | **3.7V LiPo Battery (800–1200mAh)** *(for battery build)* | ~7–10 hours of continuous play |
| — | 26AWG silicone wire, heat shrink, 3D-printed enclosure | Add rubber feet + washers for nice tabletop weight |

> **⚠️ 60mm Arcade Button LED Note:** Most 60mm dome arcade buttons ship with a **12V** LED module inside, which will be very dim or completely dark on 3.3V GPIO (especially Blue and Green). Twist out the bulb holder and swap in a standard 3V 5mm LED + resistor.

---

## 🔌 Wiring Diagram

The pinout (`D3`, `D4`, `D5`) is identical on both **XIAO ESP32-S3** and **XIAO ESP32-C3**.

| Component | Pin / Leg | XIAO Pin |
|---|---|---|
| Arcade Button (microswitch) | `NO` / `COM` | `D3` and `GND` |
| Button LED (3V) | `+` (Anode) via 47–100Ω / `-` (Cathode) | `D4` and `GND` |
| Passive Buzzer | `+` via 100Ω / `-` | `D5` and `GND` |
| External Wi-Fi Antenna | u.FL connector | Snap onto XIAO *(required for range!)* |

```text
                Seeed Studio XIAO ESP32-S3 (or C3)
               ┌──────────────────────────────────┐
               │             [USB-C]              │
               │ D0                           5V  │
               │ D1                          GND  ├───┬───────┬───────┐
               │ D2                         3V3   │   │       │       │
   Button ─────┤ D3                          D10  │   │       │       │
               │                                  │   │       │       │
   [47-100Ω]───┤ D4                           D9  │   │       │       │
       │       │                                  │   │       │       │
     (LED)     │                                  │   │       │       │
       └───────┼──────────────────────────────────┼───┘       │       │
               │                                  │           │       │
    [100Ω]─────┤ D5                           D8  │           │       │
       │       │                                  │           │       │
   (Buzzer)────┼──────────────────────────────────┼───────────┘       │
               │ D6                           D7  │                   │
               └──────────────────────────────────┘                   │
   Button other leg ──────────────────────────────────────────────────┘
```

### Battery & Power Switch (Underside Pads)
- **LiPo Black (`-`)** → **`BAT-`** pad on the bottom of the XIAO
- **LiPo Red (`+`)** → **Rocker Switch** → **`BAT+`** pad on the bottom of the XIAO
- Leave the switch **ON** while plugged into USB-C to recharge via the XIAO's built-in charger.

---

## 🚀 Getting Started (Flashing Firmware)

1. Install **Arduino IDE** and add the ESP32 board manager URL under *File → Preferences*:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Install **esp32 by Espressif Systems** via *Tools → Board → Boards Manager*.
3. Select your board: *Tools → Board → esp32 → **XIAO_ESP32S3*** (or `XIAO_ESP32C3`).
4. *(Optional for serial debugging)* Enable *Tools → **USB CDC On Boot** → **Enabled***.
5. Open `turn_puck.ino`:
   - For **Puck #1 (Host)**, set:
     ```cpp
     #define IS_HOST true
     ```
     and upload.
   - For **Pucks #2–#4 (Nodes)**, change it to:
     ```cpp
     #define IS_HOST false
     ```
     and upload to each remaining board.
6. Snap the included Wi-Fi antennas onto every XIAO, power them on, and tap in your turn order!

---

## 🗺️ Roadmap / Ideas

- [ ] 3D-printed puck enclosure STL files
- [ ] Battery voltage divider + low-battery warning blink on boot
- [ ] Optional idle-turn nudge (faster pulse after X minutes)
- [ ] Optional Host Wi-Fi AP web dashboard for turn-time stats

---

## 📄 License

This project is open source under the [MIT License](LICENSE).
