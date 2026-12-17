# TurnPuck 🎲🔴🟢🟡🔵

Wireless, battery-powered tabletop buttons for board game nights. Slap your button to end your turn—the next player's puck lights up, plays a gentle chime, and starts their turn timer on its OLED screen.

Built with **Seeed Studio XIAO ESP32-S3** and **ESP-NOW**—no Wi-Fi router, no phone app, no hardcoded MAC addresses, and **100% identical firmware on every puck**.

---

## ✨ Features

- **Zero-config wireless (ESP-NOW):** Works at any house with <5 ms latency.
- **Any puck can be Host:** Flash the exact same code to every puck—whichever puck starts setup becomes Host.
- **0.96" Dual-Color OLED Display:** Top yellow bar shows player number (`P1`–`P8`, `*` for Host) and status (`YOUR TURN`, `WAIT: P3`, `PASSED`); bottom blue area shows the **live turn timer**, **your total game time**, and a **live hold progress bar** when holding the button.
- **Tap-to-Order setup:** Tap pucks in clockwise (or custom) turn order for 2–8 players. Re-order turns between rounds anytime.
- **One-button Power On/Off:** ESP32-S3 Deep Sleep with 0.8s hold-to-wake (ignores bag bumps), group shutoff, and 30-minute auto-sleep.
- **Unlimited turn recall (Undo) & Pass for the round:** Double-tap to recall your turn anytime, or hold 1.2s (with confirmation beep) to pass for the round.

---

## 🎮 Controls & LED Guide

### Power & Setup
1. **Wake up:** Hold the button **0.8s** until it chimes.
2. **Start Turn-Order Setup:** Hold **any** puck **1.2s** → all pucks enter Setup Mode and blink fast.
3. **Set Turn Order:** Players tap their pucks in turn order (rising chime + solid LED).
4. **Start Game:** Hold the Host puck **1.2s** → Player 1's puck glows, chimes, and starts the timer.

### During Gameplay

| Action | Who | Result |
|---|---|---|
| **Short press** | Active player | Ends turn → next player glows & chimes |
| **Double-tap** | Previous player | **Recall turn (Undo)** — no time limit |
| **Hold 1.2s** *(beep)* | Active player | **Pass for the round** (auto-resets when all pass) |
| **Hold 3.0s** *(2-note beep)* | Any puck | Become Host & re-enter **Setup Mode** |
| **Hold 5.0s** *(chime)* | Any puck | **Power off all pucks** (Deep Sleep) |

---

## 🛠️ Bill of Materials (Per Puck)

| Qty | Component | Notes |
|---|---|---|
| 1 | **Seeed Studio XIAO ESP32-S3** | Built-in USB-C charger + included snap-on Wi-Fi antenna |
| 1 | **0.96" I2C OLED (128×64, Yellow/Blue)** | SSD1315 / SSD1306 *(optional—firmware works with or without it)* |
| 1 | **60mm LED Arcade Button** | Red, Green, Yellow, Blue |
| 1 | **5mm 3V LED** | Replaces the stock 12V LED module inside the arcade button |
| 1 | **Passive Piezo Buzzer (3–5V)** | *Passive* so it plays soft musical chimes |
| 1 | **47Ω–100Ω Resistor** | LED resistor (~100Ω Red/Yellow, ~47Ω Blue/Green/White) |
| 1 | **100Ω Resistor** | Series resistor for the passive buzzer |
| 1 | **Keeppower 1S1P 16340 (700 mAh)** | 3.7V Li-ion with **built-in PCB protection** & pre-attached leads |
| — | 26AWG silicone wire, heat shrink, magnets, 3D-printed housing | Magnetic lid enclosure |

> **⚠️ 60mm Arcade Button LED Note:** Standard 60mm arcade buttons ship with a **12V** LED module, which is dim/dark on 3.3V GPIO (especially Blue/Green). Swap it for a standard 3V 5mm LED + resistor.

---

## 🔌 Wiring (Identical on All Pucks)

| Component | Connection | XIAO ESP32-S3 Pin |
|---|---|---|
| Arcade Button (microswitch) | `NO` / `COM` | `D3` (GPIO4 / RTC wake) and `GND` |
| Button LED (3V) | `+` via 47–100Ω / `-` | `D4` and `GND` |
| Passive Buzzer | `+` via 100Ω / `-` | `D5` and `GND` |
| 0.96" I2C OLED *(check module pin labels!)* | `VCC` / `GND` / `SDA` / `SCL` | `3V3` / `GND` / `D8` / `D9` |
| Protected 1S Li-ion Battery | Red (`+`) / Black (`-`) | Underside **`BAT+`** and **`BAT-`** pads |
| Wi-Fi Antenna | u.FL connector | Snap onto XIAO *(required for range!)* |

### Charging
Plug any **5V USB-C cable** into the XIAO to recharge (put the puck into Deep Sleep first for best charging speed).

---

## 🚀 Flashing Firmware (Arduino IDE)

1. In *File → Preferences*, add to *Additional Boards Manager URLs*:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Install **esp32 by Espressif Systems** via Boards Manager.
3. Install **Adafruit SSD1306** via Library Manager *(click "Install All" to include **Adafruit GFX**)*.
4. Select **Tools → Board → esp32 → `XIAO_ESP32S3`**.
5. Flash `turn_puck_oled.ino` to every puck—no per-puck edits needed!

---

## 📄 License

Open source under the [MIT License](LICENSE).
