#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>
#include <driver/rtc_io.h>

// Pins (Seeed Studio XIAO ESP32-S3: D3 = GPIO4, RTC-capable for deep sleep wake)
constexpr uint8_t PIN_BUTTON = D3;
constexpr uint8_t PIN_LED    = D4;
constexpr uint8_t PIN_BUZZER = D5;

// Protocol
constexpr uint8_t  ESP_NOW_CHANNEL = 1;
constexpr uint16_t PACKET_MAGIC    = 0xB642;
constexpr uint8_t  MAX_PLAYERS     = 8;

// Timings (ms)
constexpr uint32_t WAKE_HOLD_MS   = 800;
constexpr uint32_t DEBOUNCE_MS    = 45;
constexpr uint32_t PASS_HOLD_MS   = 1200; // Start game (Host) / Pass round (Active) / Claim Host (Wait)
constexpr uint32_t RESET_HOLD_MS  = 3000; // Any puck: become Host & reset turn order
constexpr uint32_t SLEEP_HOLD_MS  = 5000; // Any puck: power off all pucks
constexpr uint32_t DOUBLE_TAP_MS  = 450;  // Recall turn (no time limit after turn end)
constexpr uint32_t HEARTBEAT_MS   = 2000;
constexpr uint32_t AUTO_SLEEP_MS  = 30UL * 60UL * 1000UL;

const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

enum MsgType : uint8_t { MSG_STATE = 1, MSG_BTN = 2, MSG_SLEEP = 3 };
enum GameMode : uint8_t { MODE_WAIT_HOST = 0, MODE_SETUP = 1, MODE_PLAYING = 2 };
enum BtnEventType : uint8_t { EVT_TAP = 1, EVT_PASS = 2, EVT_UNDO = 3 };
enum ChimeType : uint8_t {
  CHIME_NONE = 0, CHIME_SETUP = 1, CHIME_REGISTERED = 2,
  CHIME_YOUR_TURN = 3, CHIME_PASS = 4, CHIME_UNDO = 5, CHIME_NEW_ROUND = 6
};

struct __attribute__((packed)) StatePacket {
  uint16_t magic;
  uint8_t  msgType;
  uint8_t  hostMac[6];
  uint8_t  mode;
  uint8_t  playerCount;
  uint8_t  players[MAX_PLAYERS][6];
  uint8_t  passedMask;
  int8_t   activeIndex;
  uint32_t seq;
  uint8_t  chimeTarget[6];
  uint8_t  chimeType;
};

struct __attribute__((packed)) BtnPacket {
  uint16_t magic;
  uint8_t  msgType;
  uint8_t  senderMac[6];
  uint8_t  event;
  uint32_t eventId;
};

struct __attribute__((packed)) SleepPacket {
  uint16_t magic;
  uint8_t  msgType;
};

// State
uint8_t     myMac[6] = {0};
bool        isHost = false;
StatePacket state = {};
uint32_t    lastSeqSeen = 0;
uint32_t    myEventCounter = 1;
uint32_t    lastActivityMs = 0;

// Host tracking
int8_t   prevActiveIndex = -1;
uint32_t lastHeartbeatMs = 0;
uint32_t lastEventIdByPlayer[MAX_PLAYERS] = {0};

// RX ring buffer
constexpr uint8_t RX_QUEUE_SIZE = 8;
struct RxItem { uint8_t data[128]; int len; };
RxItem rxQueue[RX_QUEUE_SIZE];
volatile uint8_t rxHead = 0, rxTail = 0;
portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;

// Button state
bool     btnRawLast = HIGH, btnStable = HIGH;
uint32_t btnDebounceMs = 0, btnPressStartMs = 0, lastInactiveTapMs = 0;
bool     beepedPass = false, beepedReset = false, firedSleep = false;

// ---- Helpers ----
bool macEquals(const uint8_t *a, const uint8_t *b) { return memcmp(a, b, 6) == 0; }

int8_t findPlayerIndex(const uint8_t *mac) {
  for (uint8_t i = 0; i < state.playerCount; i++) {
    if (macEquals(state.players[i], mac)) return i;
  }
  return -1;
}

bool isMyTurn() {
  return state.mode == MODE_PLAYING && state.activeIndex >= 0 &&
         macEquals(state.players[state.activeIndex], myMac);
}

// ---- Sound ----
void playNote(uint16_t freq, uint16_t durMs, uint16_t gapMs = 20) {
  tone(PIN_BUZZER, freq, durMs);
  delay(durMs + gapMs);
  noTone(PIN_BUZZER);
}

void playWakeChime()  { playNote(523, 60); playNote(784, 90); }
void playSleepChime() { playNote(659, 70); playNote(523, 70); playNote(392, 130); }
void playTick()       { playNote(880, 35, 0); }

void playChime(uint8_t chimeType, int8_t myIdx) {
  switch (chimeType) {
    case CHIME_SETUP:      playNote(523, 70); playNote(392, 90); break;
    case CHIME_REGISTERED: {
      const uint16_t scale[8] = {523, 587, 659, 784, 880, 988, 1047, 1175};
      playNote((myIdx >= 0 && myIdx < 8) ? scale[myIdx] : 659, 110);
      break;
    }
    case CHIME_YOUR_TURN:  playNote(587, 90); playNote(880, 150); break;
    case CHIME_PASS:       playNote(440, 80); playNote(330, 140); break;
    case CHIME_UNDO:       playNote(659, 70); playNote(523, 70); playNote(659, 90); break;
    case CHIME_NEW_ROUND:  playNote(523, 80); playNote(659, 80); playNote(784, 80); playNote(1047, 160); break;
    default: break;
  }
}

// ---- Deep Sleep ----
void enterDeepSleep(bool withChime) {
  analogWrite(PIN_LED, 0);
  digitalWrite(PIN_LED, LOW);
  if (withChime) playSleepChime();

  // Wait for button release so we don't wake immediately
  while (digitalRead(PIN_BUTTON) == LOW) delay(10);
  delay(120);

  esp_now_deinit();
  WiFi.mode(WIFI_OFF);

  gpio_num_t wakePin = (gpio_num_t)PIN_BUTTON;
  rtc_gpio_init(wakePin);
  rtc_gpio_set_direction(wakePin, RTC_GPIO_MODE_INPUT_ONLY);
  rtc_gpio_pullup_en(wakePin);
  rtc_gpio_pulldown_dis(wakePin);
  esp_sleep_enable_ext0_wakeup(wakePin, 0); // Wake on LOW
  esp_deep_sleep_start();
}

void broadcastSleepAll() {
  SleepPacket pkt = { PACKET_MAGIC, MSG_SLEEP };
  esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
  delay(15);
  esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
  enterDeepSleep(true);
}

// ---- ESP-NOW RX ----
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
void onEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
#else
void onEspNowRecv(const uint8_t *mac, const uint8_t *data, int len) {
#endif
  if (len <= 0 || len > (int)sizeof(rxQueue[0].data)) return;
  portENTER_CRITICAL(&rxMux);
  uint8_t next = (rxHead + 1) % RX_QUEUE_SIZE;
  if (next != rxTail) {
    memcpy(rxQueue[rxHead].data, data, len);
    rxQueue[rxHead].len = len;
    rxHead = next;
  }
  portEXIT_CRITICAL(&rxMux);
}

// ---- State Sync ----
void applyState(const StatePacket &incoming) {
  // Step down if another puck took over as Host
  if (isHost && !macEquals(incoming.hostMac, myMac)) {
    isHost = false;
  }
  bool isNew = (incoming.seq != lastSeqSeen) || !macEquals(incoming.hostMac, state.hostMac);
  state = incoming;

  if (isNew) {
    lastSeqSeen = incoming.seq;
    lastActivityMs = millis();
    bool chimeForMe = macEquals(incoming.chimeTarget, myMac) ||
                      macEquals(incoming.chimeTarget, BROADCAST_MAC);
    if (chimeForMe && incoming.chimeType != CHIME_NONE) {
      playChime(incoming.chimeType, findPlayerIndex(myMac));
    }
  }
}

// ---- Host Logic (any puck can run this!) ----
void broadcastState(const uint8_t *chimeTarget, uint8_t chimeType, bool bumpSeq) {
  state.magic = PACKET_MAGIC;
  state.msgType = MSG_STATE;
  memcpy(state.hostMac, myMac, 6);
  if (bumpSeq) {
    state.seq++;
    memcpy(state.chimeTarget, chimeTarget, 6);
    state.chimeType = chimeType;
  }
  esp_now_send(BROADCAST_MAC, (uint8_t *)&state, sizeof(state));
  if (bumpSeq) {
    delay(15);
    esp_now_send(BROADCAST_MAC, (uint8_t *)&state, sizeof(state));
  }
  applyState(state);
  lastHeartbeatMs = millis();
}

void becomeHostAndSetup() {
  isHost = true;
  state.mode = MODE_SETUP;
  state.playerCount = 0;
  state.passedMask = 0;
  state.activeIndex = -1;
  prevActiveIndex = -1;
  memset(state.players, 0, sizeof(state.players));
  memset(lastEventIdByPlayer, 0, sizeof(lastEventIdByPlayer));
  broadcastState(BROADCAST_MAC, CHIME_SETUP, true);
}

void hostStartGame() {
  if (state.playerCount < 1) { playNote(220, 150); return; }
  state.mode = MODE_PLAYING;
  state.passedMask = 0;
  state.activeIndex = 0;
  prevActiveIndex = -1;
  broadcastState(state.players[0], CHIME_YOUR_TURN, true);
}

int8_t findNextActivePlayer(int8_t fromIdx) {
  for (uint8_t step = 1; step <= state.playerCount; step++) {
    int8_t idx = (fromIdx + step) % state.playerCount;
    if ((state.passedMask & (1 << idx)) == 0) return idx;
  }
  return -1;
}

void hostHandleButtonEvent(const uint8_t *senderMac, uint8_t evt, uint32_t eventId) {
  int8_t idx = findPlayerIndex(senderMac);
  if (idx >= 0 && eventId != 0) {
    if (lastEventIdByPlayer[idx] == eventId) return;
    lastEventIdByPlayer[idx] = eventId;
  }

  if (state.mode == MODE_SETUP) {
    if (evt == EVT_TAP && idx < 0 && state.playerCount < MAX_PLAYERS) {
      uint8_t newIdx = state.playerCount++;
      memcpy(state.players[newIdx], senderMac, 6);
      lastEventIdByPlayer[newIdx] = eventId;
      broadcastState(senderMac, CHIME_REGISTERED, true);
    }
    return;
  }

  if (state.mode != MODE_PLAYING || idx < 0) return;

  if (evt == EVT_TAP && idx == state.activeIndex) {
    prevActiveIndex = state.activeIndex;
    int8_t nextIdx = findNextActivePlayer(state.activeIndex);
    if (nextIdx >= 0) {
      state.activeIndex = nextIdx;
      broadcastState(state.players[state.activeIndex], CHIME_YOUR_TURN, true);
    }
  } else if (evt == EVT_PASS && idx == state.activeIndex) {
    state.passedMask |= (1 << idx);
    prevActiveIndex = -1;
    int8_t nextIdx = findNextActivePlayer(idx);
    if (nextIdx < 0) {
      state.passedMask = 0;
      state.activeIndex = 0;
      broadcastState(BROADCAST_MAC, CHIME_NEW_ROUND, true);
    } else {
      state.activeIndex = nextIdx;
      broadcastState(state.players[state.activeIndex], CHIME_YOUR_TURN, true);
    }
  } else if (evt == EVT_UNDO && idx == prevActiveIndex) {
    // No time limit on recalling your turn
    state.activeIndex = prevActiveIndex;
    prevActiveIndex = -1;
    broadcastState(state.players[state.activeIndex], CHIME_UNDO, true);
  }
}

void emitButtonEvent(uint8_t evt) {
  uint32_t eid = myEventCounter++;
  if (isHost) {
    hostHandleButtonEvent(myMac, evt, eid);
  } else {
    BtnPacket pkt = { PACKET_MAGIC, MSG_BTN, {0}, evt, eid };
    memcpy(pkt.senderMac, myMac, 6);
    esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
    delay(15);
    esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
  }
}

// ---- Button Handling (with live confirmation beeps while holding) ----
void updateButton() {
  uint32_t now = millis();
  bool raw = digitalRead(PIN_BUTTON);

  if (raw != btnRawLast) { btnDebounceMs = now; btnRawLast = raw; }

  if ((now - btnDebounceMs) >= DEBOUNCE_MS && raw != btnStable) {
    btnStable = raw;
    lastActivityMs = now;

    if (btnStable == LOW) {
      btnPressStartMs = now;
      beepedPass = beepedReset = firedSleep = false;
    } else {
      if (firedSleep) return;
      uint32_t held = now - btnPressStartMs;

      if (held >= RESET_HOLD_MS && state.mode != MODE_WAIT_HOST) {
        becomeHostAndSetup();
      } else if (held >= PASS_HOLD_MS) {
        if (state.mode == MODE_WAIT_HOST) {
          becomeHostAndSetup();
        } else if (state.mode == MODE_SETUP && isHost) {
          hostStartGame();
        } else if (state.mode == MODE_PLAYING && isMyTurn()) {
          playChime(CHIME_PASS, findPlayerIndex(myMac));
          emitButtonEvent(EVT_PASS);
        }
      } else {
        // Short press
        if (state.mode == MODE_SETUP) {
          emitButtonEvent(EVT_TAP);
        } else if (state.mode == MODE_PLAYING) {
          if (isMyTurn()) {
            playTick();
            emitButtonEvent(EVT_TAP);
          } else {
            if ((now - lastInactiveTapMs) <= DOUBLE_TAP_MS) {
              lastInactiveTapMs = 0;
              emitButtonEvent(EVT_UNDO);
            } else {
              lastInactiveTapMs = now;
            }
          }
        }
      }
    }
  }

  // Live feedback while button is held down
  if (btnStable == LOW && !firedSleep) {
    uint32_t held = now - btnPressStartMs;

    // 1.2s confirmation beep (Skip/Pass, Start Game, or Claim Host)
    if (!beepedPass && held >= PASS_HOLD_MS) {
      beepedPass = true;
      bool canShortHold = (state.mode == MODE_WAIT_HOST) ||
                          (state.mode == MODE_SETUP && isHost) ||
                          (state.mode == MODE_PLAYING && isMyTurn());
      if (canShortHold) playNote(660, 80, 0);
    }

    // 3.0s confirmation beep (Become Host & Reset Turn Order)
    if (!beepedReset && held >= RESET_HOLD_MS && state.mode != MODE_WAIT_HOST) {
      beepedReset = true;
      playNote(523, 60); playNote(659, 60, 0);
    }

    // 5.0s hold -> Power off ALL pucks
    if (held >= SLEEP_HOLD_MS) {
      firedSleep = true;
      broadcastSleepAll();
    }
  }
}

// ---- LED Animations ----
void updateLed() {
  uint32_t now = millis();
  int8_t myIdx = findPlayerIndex(myMac);
  uint8_t b = 0;

  if (state.mode == MODE_WAIT_HOST) {
    b = ((now / 700) % 2 == 0) ? 70 : 0; // Slow idle blink waiting for any puck to claim Host
  } else if (state.mode == MODE_SETUP) {
    b = (myIdx >= 0) ? 140 : (((now / 220) % 2 == 0) ? 180 : 0);
  } else if (state.mode == MODE_PLAYING) {
    if (isMyTurn()) {
      float phase = (now % 1600) / 1600.0f * TWO_PI;
      b = (uint8_t)(147.0f + 108.0f * sinf(phase));
    } else if (myIdx >= 0 && (state.passedMask & (1 << myIdx))) {
      uint32_t t = now % 3000;
      b = ((t < 100) || (t >= 220 && t < 320)) ? 35 : 0;
    }
  }
  analogWrite(PIN_LED, b);
}

// ---- Incoming Packets ----
void processRxQueue() {
  while (true) {
    RxItem item;
    bool hasItem = false;
    portENTER_CRITICAL(&rxMux);
    if (rxTail != rxHead) {
      item = rxQueue[rxTail];
      rxTail = (rxTail + 1) % RX_QUEUE_SIZE;
      hasItem = true;
    }
    portEXIT_CRITICAL(&rxMux);
    if (!hasItem) break;
    if (item.len < 3) continue;

    uint16_t magic = item.data[0] | (item.data[1] << 8);
    if (magic != PACKET_MAGIC) continue;
    uint8_t msgType = item.data[2];

    if (msgType == MSG_SLEEP) {
      enterDeepSleep(true);
    } else if (msgType == MSG_STATE && item.len == sizeof(StatePacket)) {
      StatePacket pkt;
      memcpy(&pkt, item.data, sizeof(pkt));
      applyState(pkt);
    } else if (isHost && msgType == MSG_BTN && item.len == sizeof(BtnPacket)) {
      BtnPacket pkt;
      memcpy(&pkt, item.data, sizeof(pkt));
      hostHandleButtonEvent(pkt.senderMac, pkt.event, pkt.eventId);
    }
  }
}

// ---- Setup & Loop ----
void setup() {
  Serial.begin(115200);
  rtc_gpio_deinit((gpio_num_t)PIN_BUTTON);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  analogWrite(PIN_LED, 0);

  // If woken from Deep Sleep, require 0.8s hold to ignore accidental bag bumps
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT0) {
    uint32_t t0 = millis();
    while (millis() - t0 < WAKE_HOLD_MS) {
      if (digitalRead(PIN_BUTTON) == HIGH) enterDeepSleep(false);
      delay(10);
    }
  }

  playWakeChime();
  analogWrite(PIN_LED, 150);
  while (digitalRead(PIN_BUTTON) == LOW) delay(10); // Wait for release
  delay(50);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(ESP_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_read_mac(myMac, ESP_MAC_WIFI_STA) != ESP_OK) {
    Serial.println("ERROR: Could not read MAC");
    while (true) delay(1000);
  }

  Serial.printf("Booting TurnPuck MAC=%02X:%02X:%02X:%02X:%02X:%02X\n",
                myMac[0], myMac[1], myMac[2], myMac[3], myMac[4], myMac[5]);

  if (esp_now_init() != ESP_OK) {
    while (true) { analogWrite(PIN_LED, 255); delay(100); analogWrite(PIN_LED, 0); delay(100); }
  }
  esp_now_register_recv_cb(onEspNowRecv);

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0;
  peer.encrypt = false;
  esp_now_add_peer(&peer);

  state.mode = MODE_WAIT_HOST;
  lastActivityMs = millis();
}

void loop() {
  processRxQueue();
  updateButton();
  updateLed();

  if (isHost && (millis() - lastHeartbeatMs >= HEARTBEAT_MS)) {
    broadcastState(BROADCAST_MAC, CHIME_NONE, false);
  }
  if (millis() - lastActivityMs >= AUTO_SLEEP_MS) {
    enterDeepSleep(true);
  }
}
