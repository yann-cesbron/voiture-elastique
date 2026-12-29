# Voiture à élastique — ESP8266

Compteur de tours pour une voiture à moteur élastique. Un ESP8266 expose un point d'accès Wi-Fi,
compte les tours de roue via un capteur à effet Hall et sert une page web temps réel (WebSocket).
L'utilisateur parle français : répondre et commenter le code en français.

## Matériel
- Carte : Wemos D1 mini 4 Mo (`board = d1_mini` ; NodeMCU → `nodemcuv2`), puce USB CH340
  (COM22 ou COM23 selon le port USB du PC — vérifier avec `Get-PnpDevice`).
- Capteur Hall roue (A3144) : OUT sur **D5 / GPIO14**, pull-up interne, interruption FALLING, 1 impulsion / tour.
- 2e capteur Hall identique « remontage » : OUT sur **D6 / GPIO12** (`HALL2_PIN`, `hall2ISR`). Incrémente
  **uniquement la Charge, seulement en mode CHARGE** ; s'additionne au capteur roue (choix utilisateur).
  `COEF_REMONTAGE` (défaut 1.0) = tours de roue par impulsion, fraction cumulée dans `remontageReste`.
  Aucune modification de l'interface ni du protocole.
- LED intégrée (D4 / GPIO2, active BAS) : flash non bloquant de `LED_FLASH_MS` (30 ms) à chaque changement
  effectif de Charge ou Décharge (rien si Charge plafonnée à 1000 ou impulsion ignorée).

- **Direction (2026-12-10, pas encore testée sur la carte)** : GY-511 en I2C (SDA **D2**, SCL **D1**, adresse mag 0x1E,
  LSM303DLHC, LSM303AGR ou LSM303D auto-détecté, magnétomètre seul, voiture à plat ; le module de l'utilisateur
  est en fait un **LSM303D en 0x1D** (WHO_AM_I 0x49), reconnu le 2026-12-10. Si absente : scan I2C affiché au démarrage) + servo SG90 sur **D7 / GPIO13**
  (`Servo.h`, 500–2400 µs). Convention : cap croissant = virage à droite, braquage > 0 = droite.
  CHARGE : servo centré. Passage en DÉCHARGE ⇒ `figerCap()` (cap visé = cap actuel), puis asservissement
  proportionnel à 50 Hz : braquage = gain × écart, limité à ± amplitude (réglée dans la page, EEPROM).
  Boutons Gauche/Droite = cap visé ± `PAS_CAP_DEG` (5°), en DÉCHARGE seulement. Calibration magnétomètre 15 s
  (min/max X,Y → offset + échelle, EEPROM) via bouton de la page. Constantes en tête de `main.cpp` :
  `BOUSSOLE_SENS`, `FILTRE_MAG`, `PAS_CAP_DEG` et valeurs par défaut `GAIN_DEFAUT`, `TRIM_DEFAUT_DEG`, `SERVO_SENS_DEFAUT` (−1).
  Depuis le 2026-12-29 (demande utilisateur), sens, gain (0–10), amplitude max (1–90°) et trim (±45°) se règlent dans la page (EEPROM).
  Angle servo = 90 + trim + sens × braquage : le trim est un décalage physique, inchangé par l'inversion du sens.

## Dépôt GitHub
- https://github.com/yann-cesbron/voiture-elastique — remote `origin`, branche `main` suivie (`git push` suffit).
- `gh` n'est pas installé sur ce PC.
- `README.md` = vitrine GitHub (capture `docs/capture-page.png`, câblage, installation, OTA, protocole).
  Les notes propres à ce PC (pilote CH340, ports COM, pare-feu) restent ici, pas dans le README.
- Capture de la page : copie de `data/index.html` + faux `WebSocket` injecté (script temporaire non versionné), puis
  `msedge --headless=new --force-device-scale-factor=2 --window-size=520,2175 --screenshot=...`.

## Structure
- `platformio.ini` — envs `usb` (esptool) et `ota` (espota, 192.168.4.1, auth `elastique`). LittleFS, ldscript 4m2m (2 Mo prog / 2 Mo FS).
  Libs : ESPAsyncTCP-esphome, ESPAsyncWebServer-esphome, ArduinoJson 7.
- `src/main.cpp` — tout le firmware (PA, ISR Hall, calculs, WebSocket, EEPROM, OTA ArduinoOTA + /update).
- `data/` — contenu LittleFS : `index.html` (page principale), `update.html` (OTA navigateur), `voiture.png` (640×427, ~260 ko).
- `images/voiture_original.png` — image source 1536×1024 (non envoyée sur la carte, trop lourde).
- `README.md` — notice utilisateur (câblage, flash, usage).
- `package-arduino/` — package IDE Arduino (2026-12-29) : **copies** de `src/main.cpp` (`VoitureElastique/VoitureElastique.ino`) et `data/`,
  bibliothèques en ZIP (`library.properties` ajouté aux deux libs esphome), `binaires/`, notice `INSTALLATION.html`.
  **À resynchroniser après toute modification de `src/` ou `data/`** (copies + binaires). Compilation de contrôle : `arduino-cli`
  (fourni avec l'IDE Arduino, `resources/app/lib/backend/resources/`), FQBN `esp8266:esp8266:d1_mini:eesz=4M2M`, cœur 3.1.2.

## Fonctionnement (spécifications validées par l'utilisateur)
- PA Wi-Fi, IP par défaut **192.168.4.1**, mot de passe `elastique` (aussi mot de passe OTA).
- **SSID = nom du véhicule** configuré (défaut `VoitureElastique`). Changer le nom redémarre le PA
  1,5 s après (`apRenameRequested` → `startAP()`), le client doit se reconnecter. `WiFi.persistent(false)`.
- Page : image en haut (1/4 écran) + nom ; cadre « Mesures » (Charge max 1000 avec barre, Décharge,
  Restants = |Charge − Décharge|, vitesse km/h sur jauge + repère max, distance m et vitesse max côte à côte,
  sans le graphe) ;
  cadre « Direction » (rose cap en haut, cap, cap visé, braquage, boutons Gauche/Droite) ;
  cadre graphe « Vitesse pendant la décharge » (sous Direction, demandé le 2026-12-10) ;
  cadre « Réglages » (reset avec confirmation, diamètre, calibration boussole, nom) ;
  cadre « Servo de direction » tout en bas (bouton « Sens : normal/inversé » dans le titre, un appui inverse ; gain + amplitude max sur une ligne avec un seul OK ;
  trim en dessous avec boutons − / + de 1° et OK). Mise en page resserrée (espacements réduits, jauge 200 px).
- Capteurs sans sens de rotation : sélecteur **CHARGE / DÉCHARGE** sur la page (le capteur roue compte
  Charge en mode CHARGE, Décharge en mode DÉCHARGE ; le capteur remontage D6 compte Charge en mode CHARGE).
  Vitesse/distance calculées seulement en Décharge ; vitesse 0 après 1,5 s sans impulsion ;
  1re impulsion après arrêt ignorée pour la vitesse. Anti-rebond 3 ms.
- Réglage **diamètre de roue en mm (défaut 100)** ; périmètre = π × diamètre (affiché à côté).
- Persistant en EEPROM : diamètre, nom, amplitude, calibration boussole, sens/gain/trim du servo (struct `Config`,
  `CFG_MAGIC = 0xCA5E0004` ; une config v3 `0xCA5E0003` est migrée en gardant tout, une v2 `0xCA5E0002` en gardant diamètre et nom).
  Les compteurs ne sont pas sauvegardés. **Changer la struct ⇒ incrémenter `CFG_MAGIC`.**

## Protocole WebSocket `/ws`
- Serveur → page toutes les 150 ms : `{"t":"state","mode":"charge|decharge","charge","chargeMax","decharge","restants","vitesse","vitesseMax","distance","hn"}`
  + direction `"bous"` (0 absente, 1 non calibrée, 2 calibrée), `"cap"` (absent si pas de mesure), `"cible"`, `"braq"` (°), `"cal"` (s restantes)
  (+ `"diametre","perimetre","nom","amplitude","gain","trim","sens"` [+ `"calFin":0|1` une fois après calibration] à la connexion et après chaque commande). `hn` = nb de valeurs d'historique.
- Page → serveur : `{"cmd":"reset"}`, `{"cmd":"mode","v":"charge|decharge"}`, `{"cmd":"cfg","diametre":<mm>,"amplitude":<°>,"gain":<g>,"trim":<°>,"sens":-1|1,"nom":"..."}`,
  `{"cmd":"dir","v":-1|1}` (gauche/droite), `{"cmd":"calib"}`,
  `{"cmd":"hist","from":<i>}` → réponse au seul client `{"t":"hist","from":i,"v":[...]}` (≤ `HIST_CHUNK` = 300 valeurs,
  centièmes de km/h). La page redemande tant que `hn` > sa longueur locale (relance après 2 s) ; `hn` < longueur ⇒ reset.

## Graphe historique de vitesse (2026-11-12)
- Firmware : `hist[HIST_MAX=1500]` (uint16, 0,01 km/h), une valeur par tour de Décharge (indice = n° de tour − 1),
  0 pour le 1er tour après un arrêt ; vidé par `resetAll()`. Non persistant.
- Page : canvas dans son propre cadre, sous « Direction » (jauge seule centrée, Distance + Vitesse max côte à côte en `.grid2`).
  Axe X = tours restants (Charge à gauche → 0 → négatif) ; bleu `#2fd3ff` = élastique (tours ≤ Charge),
  rose `#ff4d6d` = inertie (tours > Charge), pointillé à 0 tour restant. Axe Y auto par paliers de 5 km/h.
- Test sans carte : Edge headless (`msedge --headless --screenshot`) sur une copie de la page avec un faux
  `WebSocket` injecté (Node/Python absents). Sous ~500 px de large, la capture headless est tronquée (artefact).

## Commandes (pio n'est pas dans le PATH ; Python non plus)
```
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb               # compiler
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb -t upload     # firmware USB
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb -t uploadfs   # pages web USB
C:\Users\yc765\.platformio\penv\Scripts\pio.exe run -e usb -t buildfs    # image LittleFS seule
```
## Mise à jour OTA (déjà implémentée, rien à ajouter)
Code : `ArduinoOTA` (espota) + route HTTP `POST /update` (firmware) / `/update?fs=1` (LittleFS) dans
`src/main.cpp` (`setupWebUpdate()`), page `data/update.html` (lien « Mise à jour OTA » en pied de page).
Toutes les méthodes nécessitent d'être connecté au PA de la voiture.

| Méthode | Comment | État sur ce PC |
|---|---|---|
| **Page web** | http://192.168.4.1/update.html → choisir `firmware.bin` ou `littlefs.bin` | Fonctionne (même mécanisme que curl) |
| **curl** | POST vers `http://192.168.4.1/update` (ou `/update?fs=1` pour les pages) | ✅ Utilisé avec succès le 2026-11-11 |
| **PlatformIO** | `pio run -e ota -t upload` / `-t uploadfs` (auth `elastique`) | ❌ Bloqué par le pare-feu Windows (entrant vers `python.exe` du `penv`) |

**Méthode d'envoi qui fonctionne (PC connecté au PA de la voiture)** — HTTP vers la route `/update` :
```
curl.exe -s -S --max-time 120 -F "file=@.pio/build/usb/littlefs.bin" "http://192.168.4.1/update?fs=1"   # pages web
curl.exe -s -S --max-time 120 -F "file=@.pio/build/usb/firmware.bin" "http://192.168.4.1/update"        # firmware
```
Réponse attendue `OK - redemarrage...` ; attendre le redémarrage (ping 192.168.4.1) entre les deux envois.
Après redémarrage, le PC peut perdre le Wi-Fi du PA et ne pas s'y reconnecter seul → demander à l'utilisateur.
Équivalent manuel : http://192.168.4.1/update.html.

Méthodes qui **échouent** sur ce PC :
- USB (`-e usb -t upload`) : `PermissionError 31` à la configuration du port. Cause : pilote CH340
  **3.9.2024.9** (`oem4.inf`). Le pilote **3.5.2019.1** est déjà dans le magasin Windows (`oem5.inf`) :
  Gestionnaire de périphériques → Mettre à jour le pilote → Choisir parmi la liste → 3.5.2019.1
  (ou, en admin, `pnputil /delete-driver oem4.inf /uninstall /force`).
  **Résolu le 2026-12-10** : le choix manuel ne tenait pas (Windows remettait la 3.9 au rebranchement),
  `oem4.inf` supprimé avec pnputil → 3.5.2019.1 actif, USB OK (D1 mini pro sur COM33). Si Windows Update
  réinstalle la 3.9, refaire la commande. Toujours passer `--upload-port COMxx` : la détection auto peut
  choisir un port Bluetooth (COM28/29). L’adaptateur FTDI apparaît sur COM35 (carte de la voiture, confirmé par l’utilisateur le 2026-12-29).
- espota (`-e ota -t upload[fs]`) : « Authenticating...OK » puis « No response from device » —
  la carte ne peut pas se reconnecter au PC (pare-feu Windows entrant). Utiliser curl ci-dessus.

## Historique
- 2026-11-09 : firmware + page initiaux, validés par l'utilisateur (« tout ok »).
- 2026-11-11 : ajout capteur remontage D6 (+ `COEF_REMONTAGE`), flash LED à chaque changement de compteur,
  correction bug page : les `onkeydown` de `#diam`/`#nom` renvoyaient `false` hors touche Entrée
  → champs non modifiables au clavier (corrigé avec un bloc `{ }`).
  Envoyés par curl `/update` (FS puis firmware), les deux ont répondu OK.

- 2026-11-12 : validé sur la carte par l'utilisateur (« tout est ok ») : champs modifiables au clavier,
  flash LED, comptage Charge par le capteur D6. Page servie identique à `data/index.html` (hash vérifié).

- 2026-11-12 : ajout du graphe historique de vitesse (voir section dédiée). Envoyé par curl (FS puis firmware,
  les deux OK) ; PC déconnecté du PA après le 2e redémarrage. Validé sur la carte par l'utilisateur (« tout est ok ») :
  tracé pendant la décharge, couleur inertie, remise à zéro qui vide le graphe.

- 2026-12-10 : ajout direction GY-511 + servo SG90 (voir Matériel). Compilé, page testée en headless ; non flashé.

- 2026-12-19 : README réécrit pour GitHub (+ capture de la page), dépôt publié sur GitHub (voir section dédiée).

- 2026-12-29 : ajout du cadre « Servo de direction » (sens, gain, amplitude, trim). Compilé, page testée en headless ; flashé le jour même en USB (FS puis firmware, COM35 via FTDI = carte de la voiture).

## État au 2026-12-10
- Direction à flasher (FS puis firmware) et à mettre en service (calibration, vérif. de `BOUSSOLE_SENS` et du sens du servo).
- Pistes évoquées non retenues pour l'instant : bascule auto Charge/Décharge, 2e capteur pour le sens,
  sauvegarde des compteurs.
