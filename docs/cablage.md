# Câblage et montage

Matériel de référence :

- carte **ESP32-WROOM-32D DevKit** (38 broches, deux rangées espacées de 25,4 mm) ;
- module **CC1101 868 MHz** vert, avec antenne ressort ;
- plaque de prototypage **7 × 9 cm** au pas de 2,54 mm ;
- **2 connecteurs femelles 20 broches** (2,54 mm) ;
- fils Dupont 10 cm ;
- boîtier **plastique** (jamais métallique).

## 1. Les connexions

| CC1101 | ESP32 | Côté de la carte ESP32 |
|---|---|---|
| VCC | **3V3** | gauche, 1re broche en haut |
| GND | **GND** | droite, 1re broche en haut |
| SCK | **GPIO18** | droite |
| MOSI (SI) | **GPIO23** | droite, 2e broche |
| MISO (SO) | **GPIO19** | droite |
| CSN (CS) | **GPIO5** | droite |
| GDO0 | **GPIO4** | droite |
| GDO2 | non connecté | |

« En haut » = côté module métallique et antenne Wi-Fi, USB en bas.

⚠️ **VCC sur 3V3, jamais sur 5V** : le CC1101 ne supporte pas 5 V.

**Exemple : module vert « CC1101 868MHz Module » à 8 demi-trous** (sans sérigraphie des
broches). D'après la fiche du vendeur, en partant de l'extrémité **opposée au quartz** :
`VCC, GND, MOSI, SCK, MISO, GDO2, GDO0, CSN` (CSN est donc la pastille la plus proche du quartz).
Côté opposé, 3 demi-trous : `GND, ANT, GND` (antenne ressort sur celui du milieu).

⚠️ **L'ordre des pastilles varie selon les fabricants de modules CC1101.** Lisez la
sérigraphie de votre module (souvent `GND VCC GDO0 CSN SCK MOSI MISO GDO2`) et vérifiez
chaque fil avant la première mise sous tension.

## 2. Brochage de l'ESP32 DevKit (38 broches)

```
              antenne Wi-Fi
           ┌───────────────────┐
     3V3 ● │                   │ ● GND
      EN ● │                   │ ● GPIO23   ← MOSI
  GPIO36 ● │                   │ ● GPIO22
  GPIO39 ● │     ESP32-WROOM   │ ● TX
  GPIO34 ● │                   │ ● RX
  GPIO35 ● │                   │ ● GPIO21
  GPIO32 ● │                   │ ● GND
  GPIO33 ● │                   │ ● GPIO19   ← MISO
  GPIO25 ● │                   │ ● GPIO18   ← SCK
  GPIO26 ● │                   │ ● GPIO5    ← CSN
  GPIO27 ● │                   │ ● GPIO17
  GPIO14 ● │                   │ ● GPIO16
  GPIO12 ● │                   │ ● GPIO4    ← GDO0
     GND ● │                   │ ● GPIO0
  GPIO13 ● │                   │ ● GPIO2
     SD2 ● │                   │ ● GPIO15
     SD3 ● │                   │ ● SD1
     CMD ● │                   │ ● SD0
      5V ● │       [USB]       │ ● CLK
           └───────────────────┘
```

Vérifiez sur la sérigraphie de votre carte : les clones ne suivent pas toujours ce plan.

## 3. Disposition sur la plaque 7 × 9 cm

```
  ┌─────────────────────────────────────────────┐
  │  ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○  │
  │  ║ barrette          ║ barrette               │
  │  ║ femelle 19 b.     ║ femelle 19 b.          │
  │  ║  (côté gauche     ║  (côté droit           │   ┌──────┐
  │  ║   de l'ESP32)     ║   de l'ESP32)  fils ═══╪═══│CC1101│ ← antenne
  │  ║                   ║                courts  │   │      │   verticale
  │  ║   10 trous        ║                        │   └──────┘
  │  ║   d'écart         ║                        │
  │  ║                   ║                        │
  │  ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○ ○  │
  └─────────────────────────────────────────────┘
        USB de l'ESP32 vers le bord de la plaque
```

1. **Coupez les deux connecteurs femelles à 19 broches** (au cutter, en sacrifiant la 20e).
2. **Soudez-les sur la plaque à 10 trous d'écart** (25,4 mm). Astuce : enfichez l'ESP32
   dans les barrettes *avant* de souder, il sert de gabarit.
3. Orientez l'ESP32 avec **l'USB vers le bord** de la plaque, pour pouvoir brancher le câble
   dans le boîtier.
4. Placez le **CC1101 sur le côté droit**, près des broches GPIO, avec des fils aussi courts
   que possible. Collez-le (double face) ou maintenez-le par ses fils.
5. **Soudez les 7 fils sur les pastilles du CC1101.** Les pastilles font environ 2 mm de pas :
   étamez la pastille, puis posez le fil pré-étamé et chauffez une seconde.
6. Reliez les fils aux pastilles de la plaque au pied des broches correspondantes de l'ESP32.
7. **Antenne ressort à la verticale**, quelques centimètres au moins de l'antenne Wi-Fi de
   l'ESP32.

## 4. Boîtier et installation

- Percez une ouverture pour le câble USB, et quelques petits trous d'aération.
- Fixez le boîtier **à moins d'un mètre du boîtier récepteur radio** de la chaudière, pas
  dans l'habillage de la chaudière (chaleur, tôle). Le récepteur émet faiblement : l'ESP32
  doit entendre ses accusés de réception.
- Alimentation : un port USB du PC Home Assistant ou un chargeur 5 V.

## 5. Premier test

Avant de fermer le boîtier :

1. Flashez `examples/exacontrol-listen.yaml` par USB.
2. Ouvrez les journaux : au démarrage, le composant `cc1101` doit afficher sa configuration
   sans erreur. Le message `Failed to verify CC1101.` indique un problème de câblage SPI
   (SCK, MOSI, MISO, CSN) ou d'alimentation.
3. Attendez au plus 10 minutes : une ligne `Frame from network …` confirme la réception.
