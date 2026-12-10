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

### Direction (boussole GY-511 + servo SG90)
| Module | ESP8266 (D1 mini) |
|---|---|
| GY-511 VIN / GND | 3V3 / GND |
| GY-511 SDA | **D2 (GPIO4)** |
| GY-511 SCL | **D1 (GPIO5)** |
| Servo SG90 signal (orange) | **D7 (GPIO13)** (`SERVO_PIN`) |
| Servo + (rouge) / − (marron) | 5V / GND (+ condensateur ~470 µF en parallèle conseillé) |

- Monter le GY-511 **à plat**, le plus loin possible des aimants des capteurs Hall, du servo et du moteur
  (≥ 5–10 cm) : ce sont des perturbations magnétiques.
- Seul le magnétomètre est utilisé (puce LSM303DLHC, LSM303AGR ou LSM303D détectée automatiquement).
- Réglages en tête de `src/main.cpp` : `GAIN_DIRECTION` (réactivité), `SERVO_CENTRE_DEG` (trim tout droit),
  `SERVO_SENS` / `BOUSSOLE_SENS` (±1, sens), `PAS_CAP_DEG` (pas des boutons), `AMPLITUDE_DEFAUT_DEG`.

**Mise en service** (voiture en mode CHARGE, page ouverte) :
1. **Calibrer la boussole** (cadre Réglages) : voiture à plat, la faire tourner lentement sur elle-même pendant 15 s.
2. Tourner la voiture à la main vers la **droite** : le **Cap** doit **augmenter**. Sinon : `BOUSSOLE_SENS = -1`.
3. Passer en DÉCHARGE (roues levées) puis tourner la voiture à gauche : les roues doivent braquer à **droite**
   pour revenir au cap (Braquage « D »). Sinon : `SERVO_SENS = -1`.
4. Si la voiture ne va pas droit servo centré : ajuster `SERVO_CENTRE_DEG`.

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
- **Direction** : en CHARGE, servo centré. Au passage en DÉCHARGE, le cap actuel est mémorisé et le servo
  braque pour le maintenir (± **Amplitude max**, réglable dans la page). Les boutons **Gauche / Droite**
  décalent le cap visé de 5° par appui.

## Image
L'image affichée est `data/voiture.png` (format paysage, idéalement < 300 ko : elle est servie par l'ESP8266).
L'original haute résolution est conservé dans `images/` (non envoyé sur la carte).

## Mises à jour OTA (sans câble)
- **PlatformIO** : connecté au PA, `pio run -e ota -t upload` (et `-t uploadfs` pour les pages).
- **Navigateur** : http://192.168.4.1/update.html → envoyer `firmware.bin` ou `littlefs.bin`
  (générés dans `.pio/build/usb/`).
