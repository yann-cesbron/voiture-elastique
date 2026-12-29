# 🏎️ Voiture à élastique — ESP8266

Compteur de tours connecté pour voiture à moteur élastique.
Un **ESP8266** (Wemos D1 mini) crée son propre réseau Wi-Fi, compte les tours de roue avec un
**capteur à effet Hall** et affiche en temps réel, sur une page web (téléphone ou PC), la charge,
la vitesse, la distance et la courbe de vitesse. Une **boussole GY-511** et un **servo SG90**
maintiennent la voiture en ligne droite pendant la course.

<p align="center">
  <img src="docs/capture-page.png" alt="Page web de la voiture (données de démonstration)" width="360">
</p>

<p align="center"><sub>Page servie par la voiture (capture avec des données de démonstration).</sub></p>

📄 Présentation du projet : [docs/Presentation_voiture_elastique.pdf](docs/Presentation_voiture_elastique.pdf)

---

## ✨ Fonctionnalités

- **Point d'accès Wi-Fi** autonome : le nom du réseau est le nom du véhicule (par défaut `VoitureElastique`),
  mot de passe `elastique`, page sur **http://192.168.4.1**.
- **Mise à jour temps réel** par WebSocket (toutes les 150 ms).
- **Mode CHARGE / DÉCHARGE** choisi sur la page (le capteur ne connaît pas le sens de rotation) :
  - CHARGE : les tours de remontage de l'élastique s'additionnent (max 1000) ;
  - DÉCHARGE : tours parcourus, vitesse (km/h), vitesse max, distance (m).
- **Restants** = |Charge − Décharge|.
- **Graphe de la vitesse** à chaque tour : en bleu tant que l'élastique pousse, en rose quand la voiture
  roule sur son inertie.
- **Direction automatique** : au passage en DÉCHARGE, le cap est mémorisé et le servo braque pour le tenir ;
  boutons Gauche / Droite pour décaler le cap visé de 5°.
- **Réglages** enregistrés (EEPROM) : diamètre de roue, calibration de la boussole, nom,
  servo de direction (inversion du sens, gain, amplitude max, trim).
- **Mise à jour sans fil (OTA)** du firmware et des pages web.
- La LED de la carte clignote à chaque tour compté.

## 🧰 Matériel

| Élément | Rôle |
|---|---|
| Wemos D1 mini (ESP8266, 4 Mo) | Cerveau, Wi-Fi, serveur web |
| 2 × capteur Hall A3144 + aimants | Tours de roue / tours de remontage |
| GY-511 (LSM303DLHC, LSM303AGR ou LSM303D) | Boussole (magnétomètre seul) |
| Servo SG90 | Direction |
| Condensateur ~470 µF | Découplage du servo (conseillé) |

## 🔌 Câblage

![Schéma de câblage](cablage-voiture_elastique.png)

| Module | Broche module | D1 mini |
|---|---|---|
| Capteur Hall **roue** | VCC / GND / OUT | 3V3 / GND / **D5 (GPIO14)** |
| Capteur Hall **remontage** | VCC / GND / OUT | 3V3 / GND / **D6 (GPIO12)** |
| GY-511 | VIN / GND | 3V3 / GND |
| GY-511 | SDA / SCL | **D2 (GPIO4)** / **D1 (GPIO5)** |
| Servo SG90 | signal (orange) | **D7 (GPIO13)** |
| Servo SG90 | + (rouge) / − (marron) | 5V / GND |

- Les sorties des capteurs Hall utilisent le pull-up interne de l'ESP8266 (pas de résistance à ajouter).
- Capteur **roue** : un aimant sur la roue → 1 impulsion par tour.
- Capteur **remontage** : compte uniquement en mode CHARGE ; 1 impulsion = `COEF_REMONTAGE` tours de roue
  (1.0 par défaut, dans `src/main.cpp`).
- Monter le GY-511 **à plat**, à 5–10 cm au moins des aimants, du servo et du moteur.

## 🚀 Installation

Projet [PlatformIO](https://platformio.org/) (VS Code). Bibliothèques installées automatiquement :
ESPAsyncTCP-esphome, ESPAsyncWebServer-esphome, ArduinoJson 7.

```bash
pio run -e usb -t upload     # firmware (USB)
pio run -e usb -t uploadfs   # pages web, dossier data/ (LittleFS)
```

Pour une carte NodeMCU, remplacer `board = d1_mini` par `board = nodemcuv2` dans `platformio.ini`.

### Avec l'IDE Arduino

Le dossier [`package-arduino/`](package-arduino/) contient le croquis, les bibliothèques, les binaires et la notice
`INSTALLATION.html` (USB et OTA) : le télécharger et ouvrir la notice dans un navigateur.

## 📱 Utilisation

1. Se connecter au Wi-Fi de la voiture (mot de passe `elastique`) et ouvrir **http://192.168.4.1**.
2. Renseigner le **diamètre de roue** (mm, 100 par défaut) : le périmètre (π × diamètre) sert au calcul
   de la vitesse et de la distance.
3. Mode **CHARGE** : remonter l'élastique, le compteur Charge augmente.
4. Mode **DÉCHARGE** : lâcher la voiture ; vitesse, distance et graphe se mettent à jour.
5. **Remise à zéro** (avec confirmation) pour un nouvel essai.

Changer le nom du véhicule renomme aussi le réseau Wi-Fi : il faut ensuite s'y reconnecter.

### Mise en service de la direction

Voiture en mode CHARGE, page ouverte :

1. **Calibrer la boussole** (cadre Réglages) : voiture à plat, la faire tourner lentement sur elle-même pendant 15 s.
2. Tourner la voiture à la main vers la **droite** : le **Cap** doit **augmenter**. Sinon : `BOUSSOLE_SENS = -1`.
3. Passer en DÉCHARGE (roues levées) puis tourner la voiture à gauche : les roues doivent braquer à **droite**
   (Braquage « D »). Sinon : bouton **Sens** du cadre « Servo de direction » (en bas de page).
4. Revenir en mode CHARGE (servo centré) et ajuster le **Trim** jusqu'à avoir les roues droites.
5. Ajuster le **Gain** (degrés de braquage par degré d'écart de cap) : l'augmenter si la voiture corrige trop
   mollement, le baisser si elle zigzague. **Amplitude max** limite le braquage de chaque côté.

Autres constantes en tête de `src/main.cpp` : `PAS_CAP_DEG` (pas des boutons), `FILTRE_MAG`, et les valeurs par défaut
`GAIN_DEFAUT`, `AMPLITUDE_DEFAUT_DEG`, `TRIM_DEFAUT_DEG`, `SERVO_SENS_DEFAUT`.

## 📡 Mise à jour sans fil (OTA)

Connecté au Wi-Fi de la voiture :

- **Navigateur** : http://192.168.4.1/update.html → envoyer `firmware.bin` ou `littlefs.bin`
  (générés dans `.pio/build/usb/`).
- **curl** :
  ```bash
  curl -F "file=@.pio/build/usb/littlefs.bin" "http://192.168.4.1/update?fs=1"   # pages web
  curl -F "file=@.pio/build/usb/firmware.bin" "http://192.168.4.1/update"        # firmware
  ```
- **PlatformIO** : `pio run -e ota -t upload` (et `-t uploadfs`), mot de passe `elastique`.

## 📁 Structure

```
├── platformio.ini        # environnements usb et ota
├── src/main.cpp          # tout le firmware
├── data/                 # pages web envoyées sur la carte (LittleFS)
│   ├── index.html        # page principale
│   ├── update.html       # mise à jour OTA
│   └── voiture.png       # image affichée (< 300 ko conseillé)
├── images/               # images sources haute résolution (non envoyées sur la carte)
├── package-arduino/      # installation avec l'IDE Arduino (croquis, bibliothèques, binaires, notice)
├── docs/                 # présentation PDF, capture de la page
└── cablage-voiture_elastique.png
```

## 🔧 Protocole WebSocket (`/ws`)

- Carte → page (150 ms) : `{"t":"state","mode":"charge|decharge","charge","chargeMax","decharge","restants",
  "vitesse","vitesseMax","distance","hn","bous","cap","cible","braq","cal"}`
  (+ `diametre`, `perimetre`, `nom`, `amplitude`, `gain`, `trim`, `sens` à la connexion et après chaque commande).
- Page → carte : `{"cmd":"reset"}`, `{"cmd":"mode","v":"charge|decharge"}`,
  `{"cmd":"cfg","diametre":…,"amplitude":…,"gain":…,"trim":…,"sens":-1|1,"nom":"…"}`, `{"cmd":"dir","v":-1|1}`, `{"cmd":"calib"}`,
  `{"cmd":"hist","from":i}` → `{"t":"hist","from":i,"v":[…]}` (vitesses en centièmes de km/h).

## 📜 Licence

Projet distribué sous licence [MIT](LICENSE).
