# Voiture à élastique — ESP8266

## Câblage
| Capteur Hall (A3144 ou équivalent) | ESP8266 (D1 mini / NodeMCU) |
|---|---|
| VCC | 3V3 |
| GND | GND |
| OUT capteur roue | **D5 (GPIO14)** — pull-up interne activé |
| OUT capteur remontage | **D6 (GPIO12)** — pull-up interne activé |

Les deux capteurs sont alimentés en parallèle (3V3 / GND).
- Capteur **roue** (D5) : un aimant sur la roue → 1 impulsion par tour (pin : `HALL_PIN`).
- Capteur **remontage** (D6) : 1 impulsion par tour de remontage (pin : `HALL2_PIN`). Il incrémente
  uniquement la Charge, et seulement en mode CHARGE. 1 tour de remontage = `COEF_REMONTAGE` tours
  de roue (1.0 par défaut, modifiable dans `src/main.cpp`).

## Premier flash (USB, PlatformIO)
1. `pio run -e usb -t upload` — firmware
2. `pio run -e usb -t uploadfs` — pages web (dossier `data/`)

## Utilisation
- Se connecter au Wi-Fi (mot de passe `elastique`), ouvrir **http://192.168.4.1**.
  Le nom du réseau est le **nom du véhicule** configuré (par défaut `VoitureElastique`).
  Après changement du nom, le PA redémarre sous le nouveau nom : s'y reconnecter.
- Réglage du **diamètre de roue** (mm, 100 par défaut) ; périmètre = π × diamètre.
- Mode **CHARGE** : les tours comptés par les deux capteurs (roue + remontage) s'additionnent
  dans le compteur Charge (max 1000).
- Mode **DÉCHARGE** : les tours comptés incrémentent Décharge, la distance, la vitesse et la vitesse max.
  Le graphe en bas du cadre « Mesures » trace la vitesse à chaque tour, des tours restants = Charge jusqu'à 0
  (en bleu, élastique), puis au-delà de 0 (en rose, la voiture roule sur son inertie). La remise à zéro l'efface.
- **Restants** = |Charge − Décharge|.
- La LED bleue de la carte clignote brièvement à chaque tour pris en compte (Charge ou Décharge).
- Le capteur ne connaît pas le sens de rotation : c'est le sélecteur CHARGE/DÉCHARGE qui l'indique.

## Image
L'image affichée est `data/voiture.png` (format paysage, idéalement < 300 ko : elle est servie par l'ESP8266).
L'original haute résolution est conservé dans `images/` (non envoyé sur la carte).

## Mises à jour OTA (sans câble)
- **PlatformIO** : connecté au PA, `pio run -e ota -t upload` (et `-t uploadfs` pour les pages).
- **Navigateur** : http://192.168.4.1/update.html → envoyer `firmware.bin` ou `littlefs.bin`
  (générés dans `.pio/build/usb/`).
