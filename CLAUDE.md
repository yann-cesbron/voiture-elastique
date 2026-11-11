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
- Capteurs sans sens de rotation : sélecteur **CHARGE / DÉCHARGE** sur la page (le capteur roue compte
  Charge en mode CHARGE, Décharge en mode DÉCHARGE ; le capteur remontage D6 compte Charge en mode CHARGE).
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
  (ou, en admin, `pnputil /delete-driver oem4.inf /uninstall /force`). Pas encore fait au 2026-11-11.
- espota (`-e ota -t upload[fs]`) : « Authenticating...OK » puis « No response from device » —
  la carte ne peut pas se reconnecter au PC (pare-feu Windows entrant). Utiliser curl ci-dessus.

## Historique
- 2026-11-09 : firmware + page initiaux, validés par l'utilisateur (« tout ok »).
- 2026-11-11 : ajout capteur remontage D6 (+ `COEF_REMONTAGE`), flash LED à chaque changement de compteur,
  correction bug page : les `onkeydown` de `#diam`/`#nom` renvoyaient `false` hors touche Entrée
  → champs non modifiables au clavier (corrigé avec un bloc `{ }`).
  Envoyés par curl `/update` (FS puis firmware), les deux ont répondu OK.

## État au 2026-11-11 / à faire à la reprise
- Vérifier sur la carte (après reconnexion au PA, Ctrl+F5) : champs modifiables au clavier, flash LED,
  comptage Charge par le capteur D6. Non encore confirmé (PC déconnecté du PA après le dernier redémarrage).
- Capteur D6 pas encore câblé / testé physiquement à notre connaissance.
- Pistes évoquées non retenues pour l'instant : bascule auto Charge/Décharge, 2e capteur pour le sens,
  sauvegarde des compteurs.
