#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_mac.h>

// ============================================================
//  CONFIG: Set to `true` on ONE puck (Host), `false` on others
// ============================================================
#define IS_HOST false

// Pins (safe on both Seeed XIAO ESP32-S3 and XIAO ESP32-C3)
constexpr uint8_t PIN_BUTTON = D3;
constexpr uint8_t PIN_LED    = D4;
constexpr uint8_t PIN_BUZZER = D5;

// Protocol settings
constexpr uint8_t  ESP_NOW_CHANNEL = 1;
constexpr uint16_t PACKET_MAGIC    = 0xB642;
constexpr uint8_t  MAX_PLAYERS     = 8;

// Timings (milliseconds)
constexpr uint32_t DEBOUNCE_MS       = 45;
constexpr uint32_t LONG_PRESS_MS     = 1200;  // Pass / Start game (Host in setup)
constexpr uint32_t RESET_HOLD_MS     = 3500;  // Host: re-enter turn-order setup
constexpr uint32_t DOUBLE_TAP_MS     = 450;   // Undo double-tap window
constexpr uint32_t UNDO_WINDOW_MS    = 5000;  // Undo allowed within 5s of turn end
constexpr uint32_t HEARTBEAT_MS      = 2000;  // Host re-broadcasts state silently

const uint8_t BROADCAST_MAC[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

// ============================================================
//  PACKET DEFINITIONS
// ============================================================
enum MsgType : uint8_t {
  MSG_STATE = 1,
  MSG_BTN   = 2
};

enum GameMode : uint8_t {
  MODE_SETUP   = 0,
  MODE_PLAYING = 1
};

enum BtnEventType : uint8_t {
  EVT_TAP  = 1,
  EVT_PASS = 2,
  EVT_UNDO = 3
};

enum ChimeType : uint8_t {
  CHIME_NONE       = 0,
  CHIME_SETUP      = 1,
  CHIME_REGISTERED = 2,
  CHIME_YOUR_TURN  = 3,
  CHIME_PASS       = 4,
  CHIME_UNDO       = 5,
  CHIME_NEW_ROUND  = 6
};

struct __attribute__((packed)) StatePacket {
  uint16_t magic;
  uint8_t  msgType;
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

// ============================================================
//  STATE & RX QUEUE
// ============================================================
uint8_t myMac[6] = {0};
StatePacket state = {};
uint32_t lastSeqSeen = 0;
uint32_t myEventCounter = 1;

// Host-only tracking
int8_t   prevActiveIndex = -1;
uint32_t lastTurnChangeMs = 0;
uint32_t lastHeartbeatMs = 0;
uint32_t lastEventIdByPlayer[MAX_PLAYERS] = {0};

// Simple thread-safe ring buffer for incoming ESP-NOW packets
constexpr uint8_t RX_QUEUE_SIZE = 8;
struct RxItem {
  uint8_t data[128];
  int len;
};
RxItem rxQueue[RX_QUEUE_SIZE];
volatile uint8_t rxHead = 0;
volatile uint8_t rxTail = 0;
portMUX_TYPE rxMux = portMUX_INITIALIZER_UNLOCKED;

// Button state machine
bool     btnRawLast = HIGH;
bool     btnStable = HIGH;
uint32_t btnDebounceMs = 0;
uint32_t btnPressStartMs = 0;
bool     btnResetFired = false;
uint32_t lastInactiveTapMs = 0;

// ============================================================
//  HELPERS
// ============================================================
bool macEquals(const uint8_t *a, const uint8_t *b) {
  return memcmp(a, b, 6) == 0;
}

int8_t findPlayerIndex(const uint8_t *mac) {
  for (uint8_t i = 0; i < state.playerCount; i++) {
    if (macEquals(state.players[i], mac)) return i;
  }
  return -1;
}

bool isMyTurn() {
  if (state.mode != MODE_PLAYING || state.activeIndex < 0) return false;
  return macEquals(state.players[state.activeIndex], myMac);
}

// ============================================================
//  SOUND EFFECTS (Gentle chimes on passive buzzer)
// ============================================================
void playNote(uint16_t freq, uint16_t durMs, uint16_t gapMs = 20) {
  tone(PIN_BUZZER, freq, durMs);
  delay(durMs + gapMs);
  noTone(PIN_BUZZER);
}

void playTick() {
  playNote(880, 35, 0);
}

void playChime(uint8_t chimeType, int8_t myIdx) {
  switch (chimeType) {
    case CHIME_SETUP:
      playNote(523, 70);  // C5
      playNote(392, 90);  // G4
      break;
    case CHIME_REGISTERED: {
      // Rising pitch per seat so order sounds musical!
      const uint16_t scale[8] = {523, 587, 659, 784, 880, 988, 1047, 1175};
      uint16_t f = (myIdx >= 0 && myIdx < 8) ? scale[myIdx] : 659;
      playNote(f, 110);
      break;
    }
    case CHIME_YOUR_TURN:
      playNote(587, 90);   // D5
      playNote(880, 150);  // A5
      break;
    case CHIME_PASS:
      playNote(440, 80);   // A4
      playNote(330, 140);  // E4
      break;
    case CHIME_UNDO:
      playNote(659, 70);   // E5
      playNote(523, 70);   // C5
      playNote(659, 90);   // E5
      break;
    case CHIME_NEW_ROUND:
      playNote(523, 80);   // C5
      playNote(659, 80);   // E5
      playNote(784, 80);   // G5
      playNote(1047, 160); // C6
      break;
    default:
      break;
  }
}

// ============================================================
//  ESP-NOW RECEIVE CALLBACK (Compatible with ESP32 Core 2.x & 3.x)
// ============================================================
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

// ============================================================
//  LOCAL STATE APPLICATION
// ============================================================
void applyState(const StatePacket &incoming) {
  bool isNewEvent = (incoming.seq != lastSeqSeen);
  state = incoming;

  if (isNewEvent) {
    lastSeqSeen = incoming.seq;
    bool chimeForMe = macEquals(incoming.chimeTarget, myMac) ||
                      macEquals(incoming.chimeTarget, BROADCAST_MAC);
    if (chimeForMe && incoming.chimeType != CHIME_NONE) {
      playChime(incoming.chimeType, findPlayerIndex(myMac));
    }
  }
}

// ============================================================
//  HOST LOGIC
// ============================================================
#if IS_HOST
void broadcastState(const uint8_t *chimeTarget, uint8_t chimeType, bool bumpSeq) {
  state.magic = PACKET_MAGIC;
  state.msgType = MSG_STATE;
  if (bumpSeq) {
    state.seq++;
    memcpy(state.chimeTarget, chimeTarget, 6);
    state.chimeType = chimeType;
  }
  esp_now_send(BROADCAST_MAC, (uint8_t *)&state, sizeof(state));
  if (bumpSeq) {
    // Send a quick second copy for reliability (nodes ignore duplicate seq chimes)
    delay(15);
    esp_now_send(BROADCAST_MAC, (uint8_t *)&state, sizeof(state));
  }
  applyState(state);
  lastHeartbeatMs = millis();
}

void hostStartSetup() {
  Serial.println("[HOST] Entering TURN ORDER SETUP mode...");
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
  if (state.playerCount < 1) {
    Serial.println("[HOST] Need at least 1 player tapped before starting!");
    playNote(220, 150);
    return;
  }
  Serial.printf("[HOST] Starting game with %u player(s)!\n", state.playerCount);
  state.mode = MODE_PLAYING;
  state.passedMask = 0;
  state.activeIndex = 0;
  prevActiveIndex = -1;
  lastTurnChangeMs = millis();
  broadcastState(state.players[0], CHIME_YOUR_TURN, true);
}

int8_t findNextActivePlayer(int8_t fromIdx) {
  for (uint8_t step = 1; step <= state.playerCount; step++) {
    int8_t idx = (fromIdx + step) % state.playerCount;
    if ((state.passedMask & (1 << idx)) == 0) {
      return idx;
    }
  }
  return -1; // Everyone has passed
}

void hostHandleButtonEvent(const uint8_t *senderMac, uint8_t evt, uint32_t eventId) {
  int8_t idx = findPlayerIndex(senderMac);

  // Deduplicate resent packets from already-known players
  if (idx >= 0 && eventId != 0) {
    if (lastEventIdByPlayer[idx] == eventId) return;
    lastEventIdByPlayer[idx] = eventId;
  }

  // ---- SETUP MODE: Tap to add yourself in turn order ----
  if (state.mode == MODE_SETUP) {
    if (evt == EVT_TAP && idx < 0 && state.playerCount < MAX_PLAYERS) {
      uint8_t newIdx = state.playerCount++;
      memcpy(state.players[newIdx], senderMac, 6);
      lastEventIdByPlayer[newIdx] = eventId;
      Serial.printf("[HOST] Registered Player #%u\n", newIdx + 1);
      broadcastState(senderMac, CHIME_REGISTERED, true);
    }
    return;
  }

  // ---- PLAYING MODE ----
  if (idx < 0) return; // Unregistered puck

  if (evt == EVT_TAP && idx == state.activeIndex) {
    // Advance to next non-passed player
    prevActiveIndex = state.activeIndex;
    lastTurnChangeMs = millis();
    int8_t nextIdx = findNextActivePlayer(state.activeIndex);
    if (nextIdx >= 0) {
      state.activeIndex = nextIdx;
      Serial.printf("[HOST] Turn -> Player #%d\n", state.activeIndex + 1);
      broadcastState(state.players[state.activeIndex], CHIME_YOUR_TURN, true);
    }
  } else if (evt == EVT_PASS && idx == state.activeIndex) {
    // Mark active player as passed for this round
    state.passedMask |= (1 << idx);
    prevActiveIndex = -1;
    Serial.printf("[HOST] Player #%d PASSED for the round.\n", idx + 1);

    int8_t nextIdx = findNextActivePlayer(idx);
    if (nextIdx < 0) {
      // Everyone passed -> start a new round!
      Serial.println("[HOST] All players passed -> NEW ROUND!");
      state.passedMask = 0;
      state.activeIndex = 0;
      broadcastState(BROADCAST_MAC, CHIME_NEW_ROUND, true);
    } else {
      state.activeIndex = nextIdx;
      broadcastState(state.players[state.activeIndex], CHIME_YOUR_TURN, true);
    }
  } else if (evt == EVT_UNDO) {
    // Allow previous player to pull the turn back within UNDO_WINDOW_MS
    if (idx == prevActiveIndex && (millis() - lastTurnChangeMs) <= UNDO_WINDOW_MS) {
      state.activeIndex = prevActiveIndex;
      prevActiveIndex = -1;
      Serial.printf("[HOST] UNDO -> back to Player #%d\n", state.activeIndex + 1);
      broadcastState(state.players[state.activeIndex], CHIME_UNDO, true);
    }
  }
}
#endif

// ============================================================
//  SEND BUTTON EVENT (Host handles locally; Node broadcasts)
// ============================================================
void emitButtonEvent(uint8_t evt) {
  uint32_t eid = myEventCounter++;
#if IS_HOST
  hostHandleButtonEvent(myMac, evt, eid);
#else
  BtnPacket pkt = {};
  pkt.magic = PACKET_MAGIC;
  pkt.msgType = MSG_BTN;
  memcpy(pkt.senderMac, myMac, 6);
  pkt.event = evt;
  pkt.eventId = eid;
  esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
  delay(15);
  esp_now_send(BROADCAST_MAC, (uint8_t *)&pkt, sizeof(pkt));
#endif
}

// ============================================================
//  BUTTON HANDLING
// ============================================================
void updateButton() {
  uint32_t now = millis();
  bool raw = digitalRead(PIN_BUTTON);

  if (raw != btnRawLast) {
    btnDebounceMs = now;
    btnRawLast = raw;
  }

  if ((now - btnDebounceMs) >= DEBOUNCE_MS && raw != btnStable) {
    btnStable = raw;

    if (btnStable == LOW) {
      // Button just pressed down
      btnPressStartMs = now;
      btnResetFired = false;
    } else {
      // Button just released
      if (btnResetFired) return; // Already handled as 3.5s host reset
      uint32_t heldMs = now - btnPressStartMs;

      if (heldMs >= LONG_PRESS_MS) {
        // ---- LONG PRESS (~1.2s - 3.5s) ----
#if IS_HOST
        if (state.mode == MODE_SETUP) {
          hostStartGame();
          return;
        }
#endif
        if (state.mode == MODE_PLAYING && isMyTurn()) {
          playChime(CHIME_PASS, findPlayerIndex(myMac));
          emitButtonEvent(EVT_PASS);
        }
      } else {
        // ---- SHORT PRESS ----
        if (state.mode == MODE_SETUP) {
          emitButtonEvent(EVT_TAP);
        } else if (state.mode == MODE_PLAYING) {
          if (isMyTurn()) {
            playTick();
            emitButtonEvent(EVT_TAP);
          } else {
            // Double-tap on inactive puck -> attempt Undo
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

  // Host 3.5s hold -> immediately enter Setup Mode while still held
#if IS_HOST
  if (btnStable == LOW && !btnResetFired && (now - btnPressStartMs) >= RESET_HOLD_MS) {
    btnResetFired = true;
    hostStartSetup();
  }
#endif
}

// ============================================================
//  LED ANIMATIONS
// ============================================================
void updateLed() {
  uint32_t now = millis();
  int8_t myIdx = findPlayerIndex(myMac);
  uint8_t brightness = 0;

  if (state.mode == MODE_SETUP) {
    if (myIdx >= 0) {
      // Registered in turn order -> steady glow
      brightness = 140;
    } else {
      // Waiting to be tapped -> fast blink
      brightness = ((now / 220) % 2 == 0) ? 180 : 0;
    }
  } else if (state.mode == MODE_PLAYING) {
    if (isMyTurn()) {
      // Active player -> smooth breathing glow (40..255)
      float phase = (now % 1600) / 1600.0f * TWO_PI;
      brightness = (uint8_t)(147.0f + 108.0f * sinf(phase));
    } else if (myIdx >= 0 && (state.passedMask & (1 << myIdx))) {
      // Passed for the round -> subtle dim double-pulse every 3s
      uint32_t t = now % 3000;
      brightness = ((t < 100) || (t >= 220 && t < 320)) ? 35 : 0;
    } else {
      // Waiting for turn -> off
      brightness = 0;
    }
  }

  analogWrite(PIN_LED, brightness);
}

// ============================================================
//  PROCESS INCOMING ESP-NOW PACKETS
// ============================================================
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

    if (msgType == MSG_STATE && item.len == sizeof(StatePacket)) {
      StatePacket pkt;
      memcpy(&pkt, item.data, sizeof(pkt));
      applyState(pkt);
    }
#if IS_HOST
    else if (msgType == MSG_BTN && item.len == sizeof(BtnPacket)) {
      BtnPacket pkt;
      memcpy(&pkt, item.data, sizeof(pkt));
      hostHandleButtonEvent(pkt.senderMac, pkt.event, pkt.eventId);
    }
#endif
  }
}

// ============================================================
//  SETUP & LOOP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(PIN_BUTTON, INPUT_PULLUP);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  analogWrite(PIN_LED, 0);

  // Init Wi-Fi in STA mode for ESP-NOW
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_channel(ESP_NOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_err_t macResult = esp_read_mac(myMac, ESP_MAC_WIFI_STA);

  if (macResult != ESP_OK) {
    Serial.printf("ERROR: Could not read MAC address (%d)\n", macResult);
    while (true) {
      delay(1000);
    }
  }

  Serial.printf("Booting TurnPuck (%s) MAC=%02X:%02X:%02X:%02X:%02X:%02X\n",
                IS_HOST ? "HOST" : "NODE",
                myMac[0], myMac[1], myMac[2], myMac[3], myMac[4], myMac[5]);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ERROR: ESP-NOW init failed!");
    while (true) {
      analogWrite(PIN_LED, 255); delay(100);
      analogWrite(PIN_LED, 0);   delay(100);
    }
  }

  esp_now_register_recv_cb(onEspNowRecv);

  // Add broadcast peer so zero MAC addresses need to be hardcoded
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, BROADCAST_MAC, 6);
  peer.channel = 0; // Use current Wi-Fi channel
  peer.encrypt = false;
  esp_now_add_peer(&peer);

#if IS_HOST
  delay(400);
  hostStartSetup();
#endif
}

void loop() {
  processRxQueue();
  updateButton();
  updateLed();

#if IS_HOST
  // Quietly re-broadcast state every 2s so late-booting pucks sync immediately
  if (millis() - lastHeartbeatMs >= HEARTBEAT_MS) {
    broadcastState(BROADCAST_MAC, CHIME_NONE, false);
  }
#endif
}
