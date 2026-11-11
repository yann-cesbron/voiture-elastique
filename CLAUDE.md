# Voiture à élastique — ESP8266

Compteur de tours pour une voiture à moteur élastique. Un ESP8266 expose un point d'accès Wi-Fi,
compte les tours de roue via un capteur à effet Hall et sert une page web temps réel (WebSocket).
L'utilisateur parle français : répondre et commenter le code en français.

## Matériel
- Carte : Wemos D1 mini 4 Mo (`board = d1_mini` ; NodeMCU → `nodemcuv2`), puce USB CH340 (COM23 sur le PC).
- Capteur Hall roue (A3144) : OUT sur **D5 / GPIO14**, pull-up interne, interruption FALLING, 1 impulsion / tour.
- 2e capteur Hall identique « remontage » : OUT sur **D6 / GPIO12** (`HALL2_PIN`, `hall2ISR`). Incrémente
  **uniquement la Charge, seulement en mode CHARGE** ; s'additionne au capteur roue (choix utilisateur).
  `COEF_REMONTAGE` (défaut 1.0) = tours de roue par impulsion, fraction cumulée dans `remontageReste`.
  Aucune modification de l'interface ni du protocole.
- LED intégrée (D4 / GPIO2, active BAS) : flash non bloquant de `LED_FLASH_MS` (30 ms) à chaque changement
  effectif de Charge ou Décharge (rien si Charge plafonnée à 1000 ou impulsion ignorée).

## Structure
- `platformio.ini` — envs `usb` (esptool) et `ota` (espota, 192.168.4.1, auth `elastique`). LittleFS, ldscript 4m2m (2 Mo prog / 2 Mo FS).
  Libs : ESPAsyncTCP-esphome, ESPAsyncWebServer-esphome, ArduinoJson 7.
- `src/main.cpp` — tout le firmware (PA, ISR Hall, calculs, WebSocket, EEPROM, OTA ArduinoOTA + /update).
- `data/` — contenu LittleFS : `index.html` (page principale), `update.html` (OTA navigateur), `voiture.png` (640×427, ~260 ko).
- `images/voiture_original.png` — image source 1536×1024 (non envoyée sur la carte, trop lourde).
- `README.md` — notice utilisateur (câblage, flash, usage).

## Fonctionnement (spécifications validées par l'utilisateur)
- PA Wi-Fi, IP par défaut **192.168.4.1**, mot de passe `elastique` (aussi mot de passe OTA).
- **SSID = nom du véhicule** configuré (défaut `VoitureElastique`). Changer le nom redémarre le PA
  1,5 s après (`apRenameRequested` → `startAP()`), le client doit se reconnecter. `WiFi.persistent(false)`.
- Page : image en haut (1/4 écran) + nom ; cadre « Mesures » (Charge max 1000 avec barre, Décharge,
  Restants = |Charge − Décharge|, vitesse km/h sur jauge + repère max, distance m, vitesse max) ;
  cadre « Réglages » (reset avec confirmation, diamètre de roue, nom du véhicule).
- Un seul capteur → pas de sens de rotation : sélecteur **CHARGE / DÉCHARGE** sur la page.
  Vitesse/distance calculées seulement en Décharge ; vitesse 0 après 1,5 s sans impulsion ;
  1re impulsion après arrêt ignorée pour la vitesse. Anti-rebond 3 ms.
- Réglage **diamètre de roue en mm (défaut 100)** ; périmètre = π × diamètre (affiché à côté).
- Persistant en EEPROM : diamètre + nom uniquement (struct `Config`, `CFG_MAGIC = 0xCA5E0002`).
  Les compteurs ne sont pas sauvegardés. **Changer la struct ⇒ incrémenter `CFG_MAGIC`.**

## Protocole WebSocket `/ws`
- Serveur → page toutes les 150 ms : `{"t":"state","mode":"charge|decharge","charge","chargeMax","decharge","restants","vitesse","vitesseMax","distance"}`
  (+ `"diametre","perimetre","nom"` à la connexion et après chaque commande).
- Page → serveur : `{"cmd":"reset"}`, `{"cmd":"mode","v":"charge|decharge"}`, `{"cmd":"cfg","diametre":<mm>,"nom":"..."}`.

## Commandes (pio n'est pas dans le PATH ; Python non plus)
```
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb               # compiler
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb -t upload     # firmware USB
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb -t uploadfs   # pages web USB
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e ota -t upload     # OTA (connecté au PA)
```
OTA navigateur : http://192.168.4.1/update.html avec `.pio/build/usb/firmware.bin` ou `littlefs.bin`.

## État au 2026-11-09
- Firmware + FS compilent (RAM 39 %, Flash 38 %). Validé par l'utilisateur (« tout ok »).
- Pas encore testé sur carte : l'upload USB échouait (`PermissionError 31` à l'ouverture de COM23),
  cause probable : pilote CH340 **3.9.2024.9** ; solution proposée : installer CH341SER 3.5.2019.1.
- Pistes évoquées non retenues pour l'instant : bascule auto Charge/Décharge, 2e capteur pour le sens,
  sauvegarde des compteurs.
