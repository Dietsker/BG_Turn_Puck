# TurnPuck 🎲🔴🟢🟡🔵

Wireless, battery-powered tabletop buttons for board game nights. Slap your button to end your turn—the next player's puck lights up and plays a gentle chime.

Built with **Seeed Studio XIAO ESP32-S3** and **ESP-NOW**—no Wi-Fi router, no phone app, no hardcoded MAC addresses, and **100% identical firmware on every puck**.

---

## ✨ Features

- **Zero-config wireless (ESP-NOW):** Works at any house with <5 ms latency.
- **Any puck can be Host:** Flash the exact same code to every puck—whichever puck starts setup becomes Host.
- **Tap-to-Order setup:** Tap pucks in clockwise (or custom) turn order for 2–8 players. Re-order turns between rounds anytime.
- **One-button Power On/Off:** Uses ESP32-S3 Deep Sleep with hold-to-wake (prevents bag bumps), group shutoff, and 30-minute auto-sleep.
- **Unlimited turn recall (Undo):** Double-tap to pull your turn back if you ended it early.
- **Pass for the round:** Long-press (with live confirmation beep) to sit out the rest of a round; auto-resets when everyone passes.

---

## 🎮 Controls & LED Guide

### Power & Setup
1. **Wake up:** Hold the button **0.8s** until it chimes. *(Brief bumps in a bag go straight back to sleep.)*
2. **Start Turn-Order Setup:** Hold **any** puck **1.2s** (plays a beep) → all pucks enter Setup Mode and blink fast.
3. **Set Turn Order:** Players tap their pucks in turn order (each plays a rising chime and turns **solid ON**).
4. **Start Game:** Hold the Host puck **1.2s** (confirmation beep) and release → Player 1's puck glows & chimes.

### During Gameplay

| Action | Who | Result |
|---|---|---|
| **Short press** | Active player | Ends turn → next player glows & chimes |
| **Double-tap** | Previous player | **Recall turn (Undo)** — no time limit |
| **Hold 1.2s** *(beep)* | Active player | **Pass for the round** (auto-resets when all pass) |
| **Hold 3.0s** *(2-note beep)* | Any puck | Become Host & re-enter **Setup Mode** |
| **Hold 5.0s** *(chime)* | Any puck | **Power off all pucks** (Deep Sleep) |

### LED Patterns

| Pattern | Meaning |
|---|---|
| Slow blink | Awake, waiting for any puck to start Setup |
| Fast blink | Setup mode — waiting to be tapped |
| Solid ON | Setup mode — registered in turn order |
| Smooth breathing glow | **Your turn!** |
| Dim double-pulse (every 3s) | Passed for this round |
| Off | Waiting for turn (or asleep) |

---

## 🛠️ Bill of Materials (Per Puck)

| Qty | Component | Notes |
|---|---|---|
| 1 | **Seeed Studio XIAO ESP32-S3** | Built-in USB-C Li-ion charger + included snap-on Wi-Fi antenna |
| 1 | **60mm LED Arcade Button** | Red, Green, Yellow, Blue |
| 1 | **5mm 3V LED** | Replaces the stock 12V LED bulb inside the arcade button |
| 1 | **Passive Piezo Buzzer (3–5V)** | *Passive* so it plays soft musical chimes |
| 1 | **47Ω–100Ω Resistor** | LED resistor (~100Ω Red/Yellow, ~47Ω Blue/Green/White) |
| 1 | **100Ω Resistor** | Series resistor for the passive buzzer |
| 1 | **Keeppower 1S1P 16340 (700 mAh)** | 3.7V Li-ion with **built-in PCB protection** & pre-attached wires |
| — | 26AWG silicone wire, heat shrink, magnets, 3D-printed housing | Magnetic lid enclosure |

> **⚠️ 60mm Arcade Button LED Note:** Standard 60mm arcade buttons ship with a **12V** LED module, which is very dim or dark on 3.3V GPIO (especially Blue/Green). Twist out the bulb holder and replace it with a 3V 5mm LED + resistor.

---

## 🔌 Wiring (Identical on All Pucks)

| Component | Connection | XIAO ESP32-S3 Pin |
|---|---|---|
| Arcade Button (microswitch) | `NO` / `COM` | `D3` (GPIO4 / RTC wake) and `GND` |
| Button LED (3V) | `+` via 47–100Ω / `-` | `D4` and `GND` |
| Passive Buzzer | `+` via 100Ω / `-` | `D5` and `GND` |
| Protected 1S Li-ion Battery | Red (`+`) / Black (`-`) | Underside **`BAT+`** and **`BAT-`** pads |
| Wi-Fi Antenna | u.FL connector | Snap onto XIAO *(required for range!)* |

### Charging
Plug any **5V USB-C cable** into the XIAO to recharge the battery (put the puck into Deep Sleep first for best charging speed).

---

## 🚀 Flashing Firmware (Arduino IDE)

1. In *File → Preferences*, add to *Additional Boards Manager URLs*:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Install **esp32 by Espressif Systems** via Boards Manager.
3. Select **Tools → Board → esp32 → `XIAO_ESP32S3`**.
4. *(Optional for Serial Monitor)* Enable **Tools → USB CDC On Boot → Enabled**.
5. Flash `turn_puck.ino` to every puck—no per-puck edits needed!

---

## 📄 License

Open source under the [MIT License](LICENSE).
