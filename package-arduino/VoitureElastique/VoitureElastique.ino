/*
 * Voiture à élastique - ESP8266
 *  - Point d'accès Wi-Fi (192.168.4.1)
 *  - Capteur à effet Hall (1 impulsion / tour de roue)
 *  - Page web dans LittleFS, données temps réel par WebSocket (/ws)
 *  - Diamètre de roue + nom du véhicule persistants en EEPROM (le nom = SSID du PA)
 *  - Mise à jour OTA : ArduinoOTA (PlatformIO / Arduino IDE) + page web /update.html
 *  - Direction : boussole GY-511 (I2C) + servo SG90, maintien du cap figé au passage en DÉCHARGE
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
#include <Wire.h>
#include <Servo.h>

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

// ---------------- Réglages direction (GY-511 + servo SG90) ----------------
// GY-511 : VIN -> 3V3, GND, SDA -> D2 (GPIO4), SCL -> D1 (GPIO5). Monté À PLAT, loin des aimants et du servo.
#define SERVO_PIN       D7          // GPIO13 - signal du servo de direction
const float    AMPLITUDE_DEFAUT_DEG = 30.0f;   // débattement max du servo de chaque côté du centre (réglable dans la page)
const float    AMPLITUDE_MAX_DEG    = 90.0f;
const float    GAIN_DEFAUT          = 1.5f;    // réactivité : degrés de braquage par degré d'écart de cap (réglable dans la page)
const float    GAIN_MAX             = 10.0f;
const float    SERVO_CENTRE_DEG     = 90.0f;   // milieu de course du servo ; "tout droit" = milieu + trim
const float    TRIM_DEFAUT_DEG      = 0.0f;    // réglable dans la page
const float    TRIM_MAX_DEG         = 45.0f;
const int8_t   SERVO_SENS_DEFAUT    = -1;      // 1 = normal, -1 = inversé (bouton de la page)
const int8_t   BOUSSOLE_SENS        = 1;       // -1 si le cap affiché DIMINUE quand la voiture tourne à droite
const float    PAS_CAP_DEG          = 5.0f;    // correction du cap cible par appui sur Gauche / Droite
const uint16_t SERVO_US_MIN = 500, SERVO_US_MAX = 2400;   // impulsions du SG90 pour 0° et 180°
const uint32_t DIR_PERIOD_MS        = 20;      // période de l'asservissement (50 Hz)
const float    FILTRE_MAG           = 0.3f;    // lissage du magnétomètre (0..1, plus petit = plus lisse mais plus lent)
const uint32_t CALIB_DUREE_MS       = 15000;   // durée de la calibration (tourner la voiture à plat sur 360°)

// ---------------- Persistance EEPROM ----------------
// Le nom du véhicule sert aussi de SSID au point d'accès (32 caractères max).
struct Config {
  uint32_t magic;
  float    diametreMm;
  char     nom[32];
  // --- ajouté en version 3 (direction) ---
  float    amplitudeDeg;   // débattement max du servo (±)
  float    magOff[2];      // calibration boussole : centre X, Y (fer dur)
  float    magEch[2];      // calibration boussole : échelle X, Y (fer doux simplifié)
  uint8_t  calOk;          // 1 = calibration valide enregistrée
  // --- ajouté en version 4 (réglages du servo) ---
  int8_t   servoSens;      // 1 = normal, -1 = inversé
  float    gain;           // degrés de braquage par degré d'écart de cap
  float    trimDeg;        // décalage de la position "tout droit" du servo
};
const uint32_t CFG_MAGIC    = 0xCA5E0004;
const uint32_t CFG_MAGIC_V3 = 0xCA5E0003;      // version précédente : tout est repris (calibration comprise)
const uint32_t CFG_MAGIC_V2 = 0xCA5E0002;      // version antérieure : diamètre + nom repris tels quels
const float    DIAMETRE_DEFAUT_MM = 100.0f;
Config cfg;

inline float perimetreMm() { return PI * cfg.diametreMm; }
inline bool  diametreValide(float d) { return d > 0 && d < 3000; }
inline bool  amplitudeValide(float a) { return a >= 1 && a <= AMPLITUDE_MAX_DEG; }
inline bool  gainValide(float g) { return g >= 0 && g <= GAIN_MAX; }
inline bool  trimValide(float t) { return t >= -TRIM_MAX_DEG && t <= TRIM_MAX_DEG; }
inline bool  sensValide(int s) { return s == 1 || s == -1; }

void initCfgServo() {
  cfg.servoSens = SERVO_SENS_DEFAUT;
  cfg.gain = GAIN_DEFAUT;
  cfg.trimDeg = TRIM_DEFAUT_DEG;
}

void initCfgDirection() {
  initCfgServo();
  cfg.amplitudeDeg = AMPLITUDE_DEFAUT_DEG;
  cfg.magOff[0] = cfg.magOff[1] = 0;
  cfg.magEch[0] = cfg.magEch[1] = 1;
  cfg.calOk = 0;
}

void saveConfig() {
  EEPROM.put(0, cfg);
  EEPROM.commit();
}

void loadConfig() {
  EEPROM.begin(sizeof(Config));
  EEPROM.get(0, cfg);
  if (cfg.magic == CFG_MAGIC_V3 && diametreValide(cfg.diametreMm)) {
    // Migration v3 -> v4 : on garde tout, on ajoute sens, gain et trim du servo
    cfg.magic = CFG_MAGIC;
    initCfgServo();
    saveConfig();
  } else if (cfg.magic == CFG_MAGIC_V2 && diametreValide(cfg.diametreMm)) {
    // Migration v2 -> v4 : on garde diamètre et nom, on ajoute les réglages de direction
    cfg.magic = CFG_MAGIC;
    initCfgDirection();
    saveConfig();
  } else if (cfg.magic != CFG_MAGIC || !diametreValide(cfg.diametreMm)) {
    cfg.magic = CFG_MAGIC;
    cfg.diametreMm = DIAMETRE_DEFAUT_MM;
    strlcpy(cfg.nom, AP_SSID, sizeof(cfg.nom));
    initCfgDirection();
    saveConfig();
  }
  if (!amplitudeValide(cfg.amplitudeDeg)) cfg.amplitudeDeg = AMPLITUDE_DEFAUT_DEG;
  if (!gainValide(cfg.gain)) cfg.gain = GAIN_DEFAUT;
  if (!trimValide(cfg.trimDeg)) cfg.trimDeg = TRIM_DEFAUT_DEG;
  if (!sensValide(cfg.servoSens)) cfg.servoSens = SERVO_SENS_DEFAUT;
  if (cfg.calOk != 1 || !(cfg.magEch[0] > 0.2f && cfg.magEch[0] < 5) || !(cfg.magEch[1] > 0.2f && cfg.magEch[1] < 5)) {
    cfg.magOff[0] = cfg.magOff[1] = 0;
    cfg.magEch[0] = cfg.magEch[1] = 1;
    cfg.calOk = 0;
  }
  cfg.nom[sizeof(cfg.nom) - 1] = 0;
  if (!cfg.nom[0]) strlcpy(cfg.nom, AP_SSID, sizeof(cfg.nom));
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

// ---------------- Direction : boussole GY-511 + servo ----------------
// Seul le magnétomètre est utilisé (voiture à plat) : l'accéléromètre serait faussé par les accélérations.
// Convention : le cap AUGMENTE quand la voiture tourne à droite ; braquage > 0 = roues à droite.
enum Boussole : uint8_t { BOUS_ABSENTE, BOUS_DLHC, BOUS_AGR, BOUS_D };   // GY-511 : LSM303DLHC, LSM303AGR ou LSM303D
uint8_t  magAddr = 0x1E;                // 0x1E (DLHC, AGR, LSM303D SA0=0) ou 0x1D (LSM303D SA0=1)
Boussole bous = BOUS_ABSENTE;
Servo    servo;
float    capDeg = 0, capCibleDeg = 0, braquageDeg = 0;
bool     capValide = false;
float    mxF = 0, myF = 0;                // champ filtré
bool     filtreInit = false;
bool     calibEnCours = false;
uint32_t calibFinMs = 0;
float    calMin[2], calMax[2];
int8_t   calFin = -1;                     // résultat de la dernière calibration à annoncer (1 ok, 0 échec)
bool     diffuserCfg = false;             // demande d'envoi de l'état complet à la page

bool i2cEcrire(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(magAddr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool i2cLire(uint8_t reg, uint8_t* buf, uint8_t n) {
  Wire.beginTransmission(magAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(magAddr, n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

bool lireMag(float& x, float& y);

void initBoussole() {
  Wire.begin(D2, D1);                         // SDA, SCL
  Wire.setClock(400000);
  uint8_t id = 0;
  if (i2cLire(0x0A, &id, 1) && id == 0x48) {           // LSM303DLHC : IRA_REG_M = 'H'
    i2cEcrire(0x00, 0x18);                              // CRA_REG_M : 75 Hz
    i2cEcrire(0x01, 0x60);                              // CRB_REG_M : ±2,5 gauss (marge pour les aimants proches)
    i2cEcrire(0x02, 0x00);                              // MR_REG_M  : mesure continue
    bous = BOUS_DLHC;
  } else if (i2cLire(0x4F, &id, 1) && id == 0x40) {    // LSM303AGR : WHO_AM_I_M
    i2cEcrire(0x60, 0x8C);                              // CFG_REG_A_M : compensation T°, 100 Hz, continu
    i2cEcrire(0x62, 0x10);                              // CFG_REG_C_M : BDU
    bous = BOUS_AGR;
  } else {                                              // LSM303D : WHO_AM_I (0x0F) = 0x49, en 0x1D ou 0x1E
    for (uint8_t a : {0x1D, 0x1E}) {
      magAddr = a;
      if (i2cLire(0x0F, &id, 1) && id == 0x49) {
        i2cEcrire(0x24, 0x70);                          // CTRL5 : magnéto haute résolution, 50 Hz
        i2cEcrire(0x25, 0x20);                          // CTRL6 : ±4 gauss (marge pour les aimants proches)
        i2cEcrire(0x26, 0x00);                          // CTRL7 : magnéto en mesure continue
        bous = BOUS_D;
        break;
      }
    }
    if (bous != BOUS_D) magAddr = 0x1E;
  }
  Serial.printf("Boussole : %s (0x%02X)\n", bous == BOUS_DLHC ? "LSM303DLHC" : bous == BOUS_AGR ? "LSM303AGR"
                : bous == BOUS_D ? "LSM303D" : "ABSENTE", magAddr);
  if (bous != BOUS_ABSENTE) {                           // 1re mesure brute, pour contrôle sur le port série
    delay(60);
    float x, y;
    if (lireMag(x, y)) Serial.printf("  Mesure brute : X=%.0f Y=%.0f\n", x, y);
    else Serial.println("  Mesure brute : echec de lecture");
  }
  if (bous == BOUS_ABSENTE) {                           // diagnostic : qui répond sur le bus I2C ?
    uint8_t r0A = 0, r4F = 0;
    bool ok0A = i2cLire(0x0A, &r0A, 1), ok4F = i2cLire(0x4F, &r4F, 1);
    Serial.printf("  0x1E reg 0x0A : %s 0x%02X | reg 0x4F : %s 0x%02X\n",
                  ok0A ? "ok" : "--", r0A, ok4F ? "ok" : "--", r4F);
    Serial.print("  Scan I2C :");
    uint8_t n = 0;
    for (uint8_t a = 1; a < 127; a++) {
      Wire.beginTransmission(a);
      if (Wire.endTransmission() == 0) {
        uint8_t who = 0;                                // WHO_AM_I (reg 0x0F) pour identifier la puce
        Wire.beginTransmission(a); Wire.write(0x0F);
        bool okW = Wire.endTransmission(false) == 0 && Wire.requestFrom(a, (uint8_t)1) == 1;
        if (okW) who = Wire.read();
        Serial.printf(" 0x%02X(WHO_AM_I %s0x%02X)", a, okW ? "" : "?", who); n++;
      }
    }
    Serial.println(n ? "" : " aucun peripherique (cablage SDA/SCL/alim ?)");
  }
}

// Lecture brute X, Y du magnétomètre (Z inutile, voiture à plat)
bool lireMag(float& x, float& y) {
  uint8_t b[6];
  if (bous == BOUS_DLHC) {
    if (!i2cLire(0x03, b, 6)) return false;             // ordre X, Z, Y ; octet fort en premier
    x = (int16_t)(b[0] << 8 | b[1]);
    y = (int16_t)(b[4] << 8 | b[5]);
  } else if (bous == BOUS_AGR) {
    if (!i2cLire(0x68, b, 6)) return false;             // ordre X, Y, Z ; octet faible en premier
    x = (int16_t)(b[1] << 8 | b[0]);
    y = (int16_t)(b[3] << 8 | b[2]);
  } else if (bous == BOUS_D) {
    if (!i2cLire(0x08 | 0x80, b, 6)) return false;      // OUT_X_L_M.. (bit 7 = auto-incrément) ; X, Y, Z, octet faible en premier
    x = (int16_t)(b[1] << 8 | b[0]);
    y = (int16_t)(b[3] << 8 | b[2]);
  } else {
    return false;
  }
  return true;
}

inline float normalise360(float a) { a = fmodf(a, 360.0f); return a < 0 ? a + 360.0f : a; }
// Écart signé cible - cap ramené dans [-180, 180[ (> 0 : il faut tourner à droite)
inline float ecartCap(float cible, float cap) { return normalise360(cible - cap + 180.0f) - 180.0f; }

void ecrireServo(float braquage) {
  float a = constrain(SERVO_CENTRE_DEG + cfg.trimDeg + cfg.servoSens * braquage, 0.0f, 180.0f);
  servo.writeMicroseconds(SERVO_US_MIN + (int)(a * (SERVO_US_MAX - SERVO_US_MIN) / 180.0f + 0.5f));
}

void demarrerCalibration() {
  if (bous == BOUS_ABSENTE) return;
  calMin[0] = calMin[1] = 1e9f;
  calMax[0] = calMax[1] = -1e9f;
  calibEnCours = true;
  calibFinMs = millis() + CALIB_DUREE_MS;
}

void finCalibration() {
  calibEnCours = false;
  float rx = (calMax[0] - calMin[0]) / 2, ry = (calMax[1] - calMin[1]) / 2;
  // Un tour complet donne un cercle (ou une ellipse) : rayons suffisants et pas trop différents
  bool ok = rx > 50 && ry > 50 && rx < 2 * ry && ry < 2 * rx;
  if (ok) {
    float r = (rx + ry) / 2;
    cfg.magOff[0] = (calMax[0] + calMin[0]) / 2;
    cfg.magOff[1] = (calMax[1] + calMin[1]) / 2;
    cfg.magEch[0] = r / rx;
    cfg.magEch[1] = r / ry;
    cfg.calOk = 1;
    saveConfig();
  }
  Serial.printf("Calibration %s (rx=%.0f ry=%.0f)\n", ok ? "OK" : "ECHEC", rx, ry);
  calFin = ok;
  diffuserCfg = true;
}

// Au passage en DÉCHARGE : le cap actuel devient le cap à tenir
void figerCap() { capCibleDeg = capDeg; }

void updateDirection() {
  static uint32_t last = 0;
  uint32_t now = millis();
  if (now - last < DIR_PERIOD_MS) return;
  last = now;

  float x, y;
  capValide = lireMag(x, y);
  if (capValide) {
    if (calibEnCours) {
      calMin[0] = min(calMin[0], x); calMax[0] = max(calMax[0], x);
      calMin[1] = min(calMin[1], y); calMax[1] = max(calMax[1], y);
    }
    // Filtre sur les composantes (pas sur l'angle : pas de problème de passage 359° -> 0°)
    if (!filtreInit) { mxF = x; myF = y; filtreInit = true; }
    else { mxF += FILTRE_MAG * (x - mxF); myF += FILTRE_MAG * (y - myF); }
    float cx = (mxF - cfg.magOff[0]) * cfg.magEch[0];
    float cy = (myF - cfg.magOff[1]) * cfg.magEch[1];
    capDeg = normalise360(BOUSSOLE_SENS * atan2f(cy, cx) * (180.0f / PI));
  }
  if (calibEnCours && (int32_t)(now - calibFinMs) >= 0) finCalibration();

  // Asservissement proportionnel, seulement en DÉCHARGE ; servo centré sinon
  float b = 0;
  if (mode == MODE_DECHARGE && capValide && !calibEnCours)
    b = constrain(cfg.gain * ecartCap(capCibleDeg, capDeg), -cfg.amplitudeDeg, cfg.amplitudeDeg);
  braquageDeg = b;
  ecrireServo(b);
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
  // Direction
  d["bous"] = bous == BOUS_ABSENTE ? 0 : (cfg.calOk ? 2 : 1);      // 0 absente, 1 non calibrée, 2 calibrée
  if (capValide) d["cap"] = (int)lroundf(capDeg) % 360;             // absent si pas de mesure
  d["cible"] = (int)lroundf(capCibleDeg) % 360;
  d["braq"] = lroundf(braquageDeg * 10) / 10.0f;                    // ° (> 0 = droite)
  int32_t resteCal = calibEnCours ? (int32_t)(calibFinMs - millis()) : 0;
  d["cal"] = resteCal > 0 ? (resteCal + 999) / 1000 : 0;            // secondes restantes de calibration
  if (withCfg) {
    d["diametre"] = cfg.diametreMm;
    d["perimetre"] = perimetreMm();
    d["nom"] = cfg.nom;
    d["amplitude"] = cfg.amplitudeDeg;
    d["gain"] = cfg.gain;
    d["trim"] = cfg.trimDeg;
    d["sens"] = cfg.servoSens;                                      // 1 normal, -1 inversé
    if (calFin >= 0) { d["calFin"] = calFin; calFin = -1; }         // résultat de calibration (une seule fois)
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
    Mode nouveau = strcmp(d["v"] | "", "decharge") == 0 ? MODE_DECHARGE : MODE_CHARGE;
    if (nouveau == MODE_DECHARGE && mode != MODE_DECHARGE) figerCap();   // cap à tenir
    mode = nouveau;
    lastPulseMs = 0;
  } else if (!strcmp(cmd, "dir")) {
    // Correction de trajectoire : v = +1 (droite) ou -1 (gauche), en DÉCHARGE seulement
    int v = d["v"] | 0;
    if (mode == MODE_DECHARGE && (v == 1 || v == -1))
      capCibleDeg = normalise360(capCibleDeg + v * PAS_CAP_DEG);
  } else if (!strcmp(cmd, "calib")) {
    demarrerCalibration();
  } else if (!strcmp(cmd, "cfg")) {
    bool changed = false;
    if (d["diametre"].is<float>()) {
      float v = d["diametre"];
      if (diametreValide(v)) { cfg.diametreMm = v; changed = true; }
    }
    if (d["amplitude"].is<float>()) {
      float v = d["amplitude"];
      if (amplitudeValide(v)) { cfg.amplitudeDeg = v; changed = true; }
    }
    if (d["gain"].is<float>()) {
      float v = d["gain"];
      if (gainValide(v)) { cfg.gain = v; changed = true; }
    }
    if (d["trim"].is<float>()) {
      float v = d["trim"];
      if (trimValide(v)) { cfg.trimDeg = v; changed = true; }
    }
    if (d["sens"].is<int>()) {
      int v = d["sens"];
      if (sensValide(v)) { cfg.servoSens = v; changed = true; }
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

  servo.attach(SERVO_PIN, SERVO_US_MIN, SERVO_US_MAX);
  ecrireServo(0);                              // roues droites
  initBoussole();

  WiFi.persistent(false);                      // le SSID vient de notre EEPROM, pas de la config SDK
  WiFi.mode(WIFI_AP);
  startAP();

  if (!LittleFS.begin()) Serial.println(F("LittleFS indisponible (faire 'Upload Filesystem Image')"));

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  setupWebUpdate();
  server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html").setCacheControl("max-age=60");
  server.onNotFound([](AsyncWebServerRequest* r) {
    // Pages absentes de LittleFS (image FS vide ou perdue) : page de secours au lieu d'une boucle de redirections
    if (!LittleFS.exists("/index.html")) {
      r->send(200, "text/html", F("<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>"
        "<h3>Pages web absentes</h3><p>Envoyer <b>littlefs.bin</b> (dossier .pio/build/usb) :</p>"
        "<form method=post action='/update?fs=1' enctype='multipart/form-data'>"
        "<input type=file name=file accept='.bin'> <button>Envoyer</button></form>"));
      return;
    }
    r->redirect("/");
  });
  server.begin();

  ArduinoOTA.setHostname("voiture-elastique");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() { LittleFS.end(); });
  ArduinoOTA.begin();
}

void loop() {
  ArduinoOTA.handle();
  updateCounters();
  updateDirection();

  if (diffuserCfg) {                           // ex. fin de calibration
    diffuserCfg = false;
    ws.textAll(buildState(true));
  }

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
