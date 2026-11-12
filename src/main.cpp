/*
 * Voiture à élastique - ESP8266
 *  - Point d'accès Wi-Fi (192.168.4.1)
 *  - Capteur à effet Hall (1 impulsion / tour de roue)
 *  - Page web dans LittleFS, données temps réel par WebSocket (/ws)
 *  - Diamètre de roue + nom du véhicule persistants en EEPROM (le nom = SSID du PA)
 *  - Mise à jour OTA : ArduinoOTA (PlatformIO / Arduino IDE) + page web /update.html
 */
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESPAsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <EEPROM.h>
#include <ArduinoOTA.h>
#include <Updater.h>
#include <ArduinoJson.h>

// ---------------- Réglages ----------------
#define HALL_PIN        D5          // GPIO14 - capteur Hall roue (A3144, sortie collecteur ouvert -> pull-up interne)
#define HALL2_PIN       D6          // GPIO12 - capteur Hall remontage (identique) : incrémente la Charge, en mode CHARGE uniquement
const float    COEF_REMONTAGE = 1.0f;          // tours de roue équivalents à 1 impulsion du capteur de remontage
#define LED_PIN         LED_BUILTIN // D4 / GPIO2 - LED bleue intégrée (active à l'état BAS)
const uint32_t LED_FLASH_MS   = 30;            // durée du flash à chaque changement de Charge/Décharge
const char*    AP_SSID        = "VoitureElastique";   // SSID/nom par défaut (ensuite = nom du véhicule)
const char*    AP_PASS        = "elastique";   // 8 caractères min. ("" = réseau ouvert)
const char*    OTA_PASS       = "elastique";
const uint16_t CHARGE_MAX     = 1000;          // tours de remontage max
const uint32_t DEBOUNCE_US    = 3000;          // anti-rebond (=> max ~330 tours/s)
const uint32_t STOP_TIMEOUT_MS = 1500;         // sans impulsion pendant ce délai => vitesse 0
const uint32_t WS_PERIOD_MS   = 150;           // fréquence d'envoi vers la page

// ---------------- Persistance EEPROM ----------------
// Le nom du véhicule sert aussi de SSID au point d'accès (32 caractères max).
struct Config {
  uint32_t magic;
  float    diametreMm;
  char     nom[32];
};
const uint32_t CFG_MAGIC = 0xCA5E0002;
const float    DIAMETRE_DEFAUT_MM = 100.0f;
Config cfg;

inline float perimetreMm() { return PI * cfg.diametreMm; }
inline bool  diametreValide(float d) { return d > 0 && d < 3000; }

void loadConfig() {
  EEPROM.begin(sizeof(Config));
  EEPROM.get(0, cfg);
  if (cfg.magic != CFG_MAGIC || !diametreValide(cfg.diametreMm)) {
    cfg.magic = CFG_MAGIC;
    cfg.diametreMm = DIAMETRE_DEFAUT_MM;
    strlcpy(cfg.nom, AP_SSID, sizeof(cfg.nom));
    EEPROM.put(0, cfg);
    EEPROM.commit();
  }
  cfg.nom[sizeof(cfg.nom) - 1] = 0;
  if (!cfg.nom[0]) strlcpy(cfg.nom, AP_SSID, sizeof(cfg.nom));
}

void saveConfig() {
  EEPROM.put(0, cfg);
  EEPROM.commit();
}

// ---------------- Comptage ----------------
volatile uint32_t isrCount = 0;
volatile uint32_t isrLastUs = 0;
volatile uint32_t isrPeriodUs = 0;

void IRAM_ATTR hallISR() {
  uint32_t now = micros();
  uint32_t dt = now - isrLastUs;
  if (dt < DEBOUNCE_US) return;
  isrPeriodUs = dt;
  isrLastUs = now;
  isrCount++;
}

// Capteur de remontage (D6) : simple comptage avec anti-rebond
volatile uint32_t isr2Count = 0;
volatile uint32_t isr2LastUs = 0;

void IRAM_ATTR hall2ISR() {
  uint32_t now = micros();
  if (now - isr2LastUs < DEBOUNCE_US) return;
  isr2LastUs = now;
  isr2Count++;
}

enum Mode : uint8_t { MODE_CHARGE, MODE_DECHARGE };
Mode     mode = MODE_CHARGE;
uint32_t charge = 0, decharge = 0;
uint32_t processedCount = 0;
uint32_t processed2Count = 0;
float    remontageReste = 0;   // fraction de tour non encore ajoutée (si COEF_REMONTAGE non entier)
uint32_t lastPulseMs = 0;
float    vitesseMs = 0, vitesseMaxMs = 0;

// Historique de vitesse : 1 valeur par tour de Décharge (centièmes de km/h).
// Indice i = tour de décharge n° i+1. Au-delà de la Charge = inertie (couleur différente sur la page).
const uint16_t HIST_MAX   = 1500;   // 1000 tours de charge max + marge d'inertie (3 ko de RAM)
const uint16_t HIST_CHUNK = 300;    // valeurs max par message WebSocket
uint16_t hist[HIST_MAX];
uint16_t histLen = 0;

void resetAll() {
  noInterrupts();
  processedCount = isrCount;
  processed2Count = isr2Count;
  interrupts();
  remontageReste = 0;
  charge = decharge = 0;
  vitesseMs = vitesseMaxMs = 0;
  histLen = 0;
  mode = MODE_CHARGE;
}

void updateCounters() {
  noInterrupts();
  uint32_t count = isrCount;
  uint32_t period = isrPeriodUs;
  uint32_t count2 = isr2Count;
  interrupts();

  uint32_t chargeAvant = charge, dechargeAvant = decharge;   // pour le flash LED

  // Capteur de remontage : ajoute à la Charge seulement en mode CHARGE (ignoré sinon)
  uint32_t delta2 = count2 - processed2Count;
  processed2Count = count2;
  if (delta2 && mode == MODE_CHARGE) {
    remontageReste += delta2 * COEF_REMONTAGE;
    uint32_t tours = (uint32_t)remontageReste;
    remontageReste -= tours;
    charge = min<uint32_t>(charge + tours, CHARGE_MAX);
  }

  uint32_t delta = count - processedCount;
  processedCount = count;
  uint32_t nowMs = millis();

  if (delta) {
    bool wasStopped = (nowMs - lastPulseMs) > STOP_TIMEOUT_MS;
    lastPulseMs = nowMs;
    if (mode == MODE_CHARGE) {
      charge = min<uint32_t>(charge + delta, CHARGE_MAX);
    } else {
      uint32_t debut = decharge;
      decharge += delta;
      // La 1re impulsion après un arrêt n'a pas de période fiable
      if (!wasStopped && period > 0) {
        vitesseMs = (perimetreMm() / 1000.0f) / (period / 1e6f);
        if (vitesseMs > vitesseMaxMs) vitesseMaxMs = vitesseMs;
      }
      // Historique : vitesse de ce(s) tour(s) (0 pour le 1er tour après un arrêt)
      uint16_t v = wasStopped ? 0 : (uint16_t)min(vitesseMs * 360.0f, 65535.0f);   // m/s -> 0,01 km/h
      for (uint32_t i = debut; i < decharge && i < HIST_MAX; i++) hist[i] = v;
      histLen = min<uint32_t>(decharge, HIST_MAX);
    }
  }
  if (mode == MODE_CHARGE || nowMs - lastPulseMs > STOP_TIMEOUT_MS) vitesseMs = 0;

  // Flash LED non bloquant à chaque incrément/décrément effectif d'un compteur
  static uint32_t ledOnMs = 0;
  static bool ledOn = false;
  if (charge != chargeAvant || decharge != dechargeAvant) {
    digitalWrite(LED_PIN, LOW);
    ledOn = true;
    ledOnMs = nowMs;
  } else if (ledOn && nowMs - ledOnMs >= LED_FLASH_MS) {
    digitalWrite(LED_PIN, HIGH);
    ledOn = false;
  }
}

// ---------------- Web ----------------
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");
bool restartRequested = false;
uint32_t restartAt = 0;
bool apRenameRequested = false;   // nouveau SSID à appliquer (après envoi de la réponse)
uint32_t apRenameAt = 0;

void startAP() {
  WiFi.softAP(cfg.nom, AP_PASS);               // IP par défaut : 192.168.4.1
  Serial.printf("PA \"%s\" -> http://%s\n", cfg.nom, WiFi.softAPIP().toString().c_str());
}

String buildState(bool withCfg) {
  JsonDocument d;
  d["t"] = "state";
  d["mode"] = mode == MODE_CHARGE ? "charge" : "decharge";
  d["charge"] = charge;
  d["chargeMax"] = CHARGE_MAX;
  d["decharge"] = decharge;
  d["restants"] = (uint32_t)abs((int32_t)charge - (int32_t)decharge);
  d["vitesse"] = vitesseMs * 3.6f;                                  // km/h
  d["vitesseMax"] = vitesseMaxMs * 3.6f;                            // km/h
  d["distance"] = decharge * perimetreMm() / 1000.0f;               // m
  d["hn"] = histLen;                                                // nb de valeurs d'historique
  if (withCfg) {
    d["diametre"] = cfg.diametreMm;
    d["perimetre"] = perimetreMm();
    d["nom"] = cfg.nom;
  }
  String s;
  serializeJson(d, s);
  return s;
}

void handleWsMessage(AsyncWebSocketClient* client, const char* data, size_t len) {
  JsonDocument d;
  if (deserializeJson(d, data, len)) return;
  const char* cmd = d["cmd"] | "";

  if (!strcmp(cmd, "hist")) {
    // Envoi d'un morceau d'historique à ce client seulement (construit à la main : pas de gros JsonDocument)
    uint32_t from = d["from"] | 0;
    uint32_t to = min<uint32_t>(histLen, from + HIST_CHUNK);
    if (from > to) from = to;
    String s;
    s.reserve(40 + (to - from) * 6);
    s = F("{\"t\":\"hist\",\"from\":");
    s += from;
    s += F(",\"v\":[");
    for (uint32_t i = from; i < to; i++) {
      if (i > from) s += ',';
      s += hist[i];
    }
    s += F("]}");
    client->text(s);
    return;
  }

  if (!strcmp(cmd, "reset")) {
    resetAll();
  } else if (!strcmp(cmd, "mode")) {
    mode = strcmp(d["v"] | "", "decharge") == 0 ? MODE_DECHARGE : MODE_CHARGE;
    lastPulseMs = 0;
  } else if (!strcmp(cmd, "cfg")) {
    bool changed = false;
    if (d["diametre"].is<float>()) {
      float v = d["diametre"];
      if (diametreValide(v)) { cfg.diametreMm = v; changed = true; }
    }
    if (d["nom"].is<const char*>()) {
      String n = d["nom"].as<String>();
      n.trim();
      if (n.length() && n != cfg.nom) {
        strlcpy(cfg.nom, n.c_str(), sizeof(cfg.nom));
        changed = true;
        apRenameRequested = true;              // le PA redémarre avec le nouveau SSID
        apRenameAt = millis() + 1500;
      }
    }
    if (changed) saveConfig();
  }
  ws.textAll(buildState(true));   // réponse immédiate à tous, config incluse
}

void onWsEvent(AsyncWebSocket*, AsyncWebSocketClient* client, AwsEventType type,
               void* arg, uint8_t* data, size_t len) {
  if (type == WS_EVT_CONNECT) {
    client->text(buildState(true));
  } else if (type == WS_EVT_DATA) {
    AwsFrameInfo* info = (AwsFrameInfo*)arg;
    if (info->final && info->index == 0 && info->len == len && info->opcode == WS_TEXT)
      handleWsMessage(client, (const char*)data, len);
  }
}

// Mise à jour par navigateur : POST /update (firmware) ou /update?fs=1 (LittleFS)
extern "C" uint32_t _FS_start;
extern "C" uint32_t _FS_end;

void setupWebUpdate() {
  server.on("/update", HTTP_POST,
    [](AsyncWebServerRequest* r) {
      bool ok = !Update.hasError();
      AsyncWebServerResponse* resp = r->beginResponse(ok ? 200 : 500, "text/plain",
                                                      ok ? "OK - redemarrage..." : "ECHEC");
      resp->addHeader("Connection", "close");
      r->send(resp);
      if (ok) { restartRequested = true; restartAt = millis() + 1000; }
    },
    [](AsyncWebServerRequest* r, const String&, size_t index, uint8_t* data, size_t len, bool final) {
      if (index == 0) {
        bool fs = r->hasParam("fs");
        Update.runAsync(true);
        size_t size;
        if (fs) {
          size = (size_t)&_FS_end - (size_t)&_FS_start;
          LittleFS.end();
        } else {
          size = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
        }
        if (!Update.begin(size, fs ? U_FS : U_FLASH)) Update.printError(Serial);
      }
      if (!Update.hasError() && Update.write(data, len) != len) Update.printError(Serial);
      if (final && !Update.end(true)) Update.printError(Serial);
    });
}

// ---------------- Setup / Loop ----------------
void setup() {
  Serial.begin(115200);
  Serial.println(F("\nVoiture a elastique"));

  loadConfig();

  pinMode(HALL_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(HALL_PIN), hallISR, FALLING);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);                 // LED éteinte
  pinMode(HALL2_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(HALL2_PIN), hall2ISR, FALLING);

  WiFi.persistent(false);                      // le SSID vient de notre EEPROM, pas de la config SDK
  WiFi.mode(WIFI_AP);
  startAP();

  if (!LittleFS.begin()) Serial.println(F("LittleFS indisponible (faire 'Upload Filesystem Image')"));

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  setupWebUpdate();
  server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html").setCacheControl("max-age=60");
  server.onNotFound([](AsyncWebServerRequest* r) { r->redirect("/"); });
  server.begin();

  ArduinoOTA.setHostname("voiture-elastique");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() { LittleFS.end(); });
  ArduinoOTA.begin();
}

void loop() {
  ArduinoOTA.handle();
  updateCounters();

  static uint32_t lastWs = 0;
  if (millis() - lastWs >= WS_PERIOD_MS) {
    lastWs = millis();
    ws.cleanupClients();
    if (ws.count()) ws.textAll(buildState(false));
  }

  if (apRenameRequested && (int32_t)(millis() - apRenameAt) > 0) {
    apRenameRequested = false;
    startAP();                                 // les clients doivent se reconnecter au nouveau réseau
  }

  if (restartRequested && (int32_t)(millis() - restartAt) > 0) ESP.restart();
}
