# Voiture à élastique — ESP8266

## Câblage
| Capteur Hall (A3144 ou équivalent) | ESP8266 (D1 mini / NodeMCU) |
|---|---|
| VCC | 3V3 |
| GND | GND |
| OUT | **D5 (GPIO14)** — pull-up interne activé |

Un aimant sur la roue → 1 impulsion par tour. (Pin modifiable : `HALL_PIN` dans `src/main.cpp`.)

## Premier flash (USB, PlatformIO)
1. `pio run -e usb -t upload` — firmware
2. `pio run -e usb -t uploadfs` — pages web (dossier `data/`)

## Utilisation
- Se connecter au Wi-Fi (mot de passe `elastique`), ouvrir **http://192.168.4.1**.
  Le nom du réseau est le **nom du véhicule** configuré (par défaut `VoitureElastique`).
  Après changement du nom, le PA redémarre sous le nouveau nom : s'y reconnecter.
- Réglage du **diamètre de roue** (mm, 100 par défaut) ; périmètre = π × diamètre.
- Mode **CHARGE** : les tours comptés remontent le compteur Charge (max 1000).
- Mode **DÉCHARGE** : les tours comptés incrémentent Décharge, la distance, la vitesse et la vitesse max.
- **Restants** = |Charge − Décharge|.
- Le capteur ne connaît pas le sens de rotation : c'est le sélecteur CHARGE/DÉCHARGE qui l'indique.

## Image
L'image affichée est `data/voiture.png` (format paysage, idéalement < 300 ko : elle est servie par l'ESP8266).
L'original haute résolution est conservé dans `images/` (non envoyé sur la carte).

## Mises à jour OTA (sans câble)
- **PlatformIO** : connecté au PA, `pio run -e ota -t upload` (et `-t uploadfs` pour les pages).
- **Navigateur** : http://192.168.4.1/update.html → envoyer `firmware.bin` ou `littlefs.bin`
  (générés dans `.pio/build/usb/`).
