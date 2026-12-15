# esphome-exacontrol

Composant [ESPHome](https://esphome.io) pour les thermostats radio **Exacontrol**
(Saunier Duval / Vaillant, 868 MHz), avec un ESP32 et un module **CC1101 868 MHz**.

*English summary below.*

> ⚠️ **Projet expérimental.** Le protocole a été décodé par rétro-ingénierie.
> Le mode écoute ne présente aucun risque. Le mode émission remplace le thermostat :
> ne l'utilisez qu'en connaissance de cause, et gardez votre thermostat d'origine
> pour revenir en arrière.

## Ce que ça fait

- **Écoute** (par défaut) : lit les échanges entre le thermostat et le récepteur de la
  chaudière et les publie dans Home Assistant :
  température ambiante (au 1/16 °C), consigne en cours, modification temporaire,
  heure de fin, heure de la chaudière, état de la liaison.
- **Émulation** (expérimental, `allow_transmit: true`) : l'ESP32 joue le rôle du thermostat
  et envoie lui-même des consignes au récepteur, avec vérification des accusés de réception.
  Objectif : laisser Home Assistant (par exemple la fonction « chaudière centrale » de
  [Versatile Thermostat](https://github.com/jmcollin78/versatile_thermostat)) décider quand
  chauffer.

## Matériel

| Élément | Remarque |
|---|---|
| ESP32 (ESP32-WROOM-32, DevKit) | n'importe quelle carte ESP32 classique |
| Module CC1101 **868 MHz** | attention, la plupart des modules vendus sont en 433 MHz |

Câblage :

| CC1101 | ESP32 |
|---|---|
| VCC | 3,3 V (pas 5 V) |
| GND | GND |
| SCK | GPIO18 |
| MOSI (SI) | GPIO23 |
| MISO (SO) | GPIO19 |
| CSN | GPIO5 |
| GDO0 | GPIO4 |

Plan de montage détaillé (plaque, boîtier, premier test) : [`docs/cablage.md`](docs/cablage.md).

## Installation

```yaml
external_components:
  - source: github://LyonelB/esphome-exacontrol
    components: [exacontrol]
```

Partez de [`examples/exacontrol-listen.yaml`](examples/exacontrol-listen.yaml).

1. Flashez l'ESP32 **sans** `network_id`.
2. Dans les journaux, relevez la ligne `Frame from network XXXXXXXX`.
3. Ajoutez `network_id: XX XX XX XX` et reflashez.

### Entités

| Plateforme | Clé | Contenu |
|---|---|---|
| sensor | `room_temperature` | température mesurée par le thermostat |
| sensor | `setpoint` | consigne en cours |
| sensor | `rssi` | niveau de réception du thermostat |
| binary_sensor | `override_active` | modification temporaire en cours |
| binary_sensor | `receiver_link` | le récepteur a répondu il y a moins de 25 minutes |
| text_sensor | `setpoint_until` | fin de validité de la consigne |
| text_sensor | `boiler_time` | heure de la chaudière |
| text_sensor | `last_frame` | dernière trame décodée (diagnostic) |
| text_sensor | `raw_frame` | chaque trame en hexadécimal, avec niveau et décalage de fréquence ; les trames émises par l'ESP32 commencent par `TX` |
| sensor | `outdoor_temperature` | température extérieure (degrés entiers, relayée par le récepteur) |
| sensor | `constant_setpoint` | température constante (programme OFF) |
| sensor | `dhw_setpoint` | consigne eau chaude |
| sensor | `vacation_temperature` | température pendant l'absence |
| binary_sensor | `heating_enabled`, `heating_program_enabled` | menu Chauffage : ON/OFF, Programme |
| binary_sensor | `dhw_enabled`, `dhw_program_enabled` | menu Eau chaude : ON/OFF, Programme |
| binary_sensor | `vacation_active` | absence programmée |
| text_sensor | `heating_program` : `monday` … `sunday` | programme du jour, `00:00 17° · 07:50 19° · 22:30 17°` |
| text_sensor | `dhw_program` : `monday` … `sunday` | programme eau chaude, `00:00 OFF · 06:00 ON · 22:00 OFF` |
| text_sensor | `vacation_start`, `vacation_end` | début et fin de l'absence |

Les réglages (programmes, eau chaude, absence…) ne passent sur la radio que lorsqu'on les
modifie sur le thermostat. Le composant les garde en mémoire flash : ils restent affichés après
un redémarrage de l'ESP32. Pour les obtenir une première fois, faites défiler chaque jour du
programme sur le thermostat en validant avec OK.

### Premiers essais d'émission

[`examples/exacontrol-test-emission.yaml`](examples/exacontrol-test-emission.yaml) garde le
thermostat d'origine en place et n'émet que sur appui d'un bouton dans Home Assistant :
demande de l'heure (aucune écriture), puis modification temporaire courte et annulation.
Avant d'émettre, recentrez `frequency` avec le décalage affiché par `raw_frame` sur les trames
du récepteur.

Résultat des premiers essais : le récepteur accepte les écritures de l'ESP32 et la chaudière les
applique, mais le thermostat d'origine contrôle à chaque échange une empreinte des réglages du
récepteur (octet `XX` de la réponse horaire). Si elle a changé, il réécrit tous ses réglages
dans les 10 minutes. Pour piloter la chaudière, l'ESP32 doit donc remplacer le thermostat.

[`examples/exacontrol-test-emulation.yaml`](examples/exacontrol-test-emulation.yaml) sert à cet
essai, thermostat sans piles : interrupteur « Émulation du thermostat » (cycle de 10 minutes
avec la température d'un capteur Home Assistant), modification temporaire, chauffage et
programme ON/OFF, température constante et programme d'un jour, le tout depuis Home Assistant.

### Émulation (expérimental)

Voir [`examples/exacontrol-emulation.yaml`](examples/exacontrol-emulation.yaml). L'ESP32 prend
la place du thermostat (piles retirées) et reprend ses menus :

- interrupteurs Chauffage, Programme chauffage, Eau chaude, Programme eau chaude ;
- nombres Consigne eau chaude et Température constante ;
- actions Home Assistant : modification temporaire (durée ou heure de fin), programme d'un ou
  plusieurs jours, absence, réglage de l'horloge de la chaudière, relecture des réglages.

Deux modes de pilotage :

- **Chaudière centrale (VTherm)** : la fonction « chaudière centrale » de
  [Versatile Thermostat](https://github.com/jmcollin78/versatile_thermostat) active
  l'interrupteur **Demande de chauffage**. Toutes les 10 minutes, et à chaque changement,
  l'ESP32 envoie la température de la pièce de référence (celle qui est la plus en dessous de
  sa consigne, calculée dans Home Assistant par
  [`exacontrol_esp32_templates.yaml`](examples/home-assistant/exacontrol_esp32_templates.yaml))
  et, pour 30 minutes, sa consigne en demande ou la consigne « repos » sinon. La chaudière se
  régule comme avec le vrai thermostat. Une modification temporaire manuelle reste prioritaire
  jusqu'à son terme.
- **Programme du récepteur** : comme le vrai thermostat. Le récepteur applique son programme,
  l'ESP32 envoie la température ambiante toutes les 10 minutes.

**Mode secours :** si Home Assistant est injoignable plus longtemps que le délai réglé
(30 minutes par défaut), la demande de chauffage est abandonnée et la consigne « repos »
est envoyée. La chaudière garde sa propre protection hors-gel.

Fonctions disponibles dans les lambdas (chaque écriture est répétée jusqu'à l'accusé du
récepteur, et refusée si `allow_transmit` est faux) :

```cpp
id(exa).request_datetime();                       // lit l'heure de la chaudière (nécessaire avant une modif. tempor.)
id(exa).send_room_temperature(19.2);
id(exa).send_override(21.5, 30);                  // 21,5 °C pendant 30 minutes
id(exa).send_override_until(21.5, 18, 30);        // 21,5 °C jusqu'à 18:30
id(exa).cancel_override();
id(exa).set_heating_enabled(true);
id(exa).set_heating_program_enabled(true);
id(exa).set_constant_setpoint(19.0);
id(exa).set_heating_program("lun-ven", "00:00 17, 06:30 19, 08:00 17, 17:30 19, 22:30 17");
id(exa).set_dhw_enabled(true);
id(exa).set_dhw_setpoint(50);
id(exa).set_dhw_program("tous", "00:00 off, 06:00 on, 22:00 off");
id(exa).set_vacation("2026-12-24 08:00", "2026-12-28 18:00", 12.0);
id(exa).cancel_vacation();
id(exa).set_boiler_datetime(2026, 12, 9, 20, 30);
id(exa).read_settings();                          // relecture (commande 29), expérimental
id(exa).get_flag(0x0003);                         // état connu d'un registre (optional<bool>)
id(exa).get_temperature(0x0040);                  // (optional<float>)
id(exa).get_day_program(false, 0);                // programme du lundi, en texte
```

Programmes : 7 plages au plus, la première à 00:00, horaires par pas de 10 minutes.
Jours : `lundi`, `lun-ven`, `1-5`, `samedi,dimanche`, `semaine`, `weekend`, `tous`.

Retour en arrière : arrêtez l'ESP32 (ou `allow_transmit: false`) et remettez les piles
du thermostat d'origine.

## Protocole

Voir [`docs/protocole.md`](docs/protocole.md). En bref : 2-FSK 38,4 kBd, réglages par défaut
du CC1101 (synchro `D391`, blanchiment PN9, CRC16), et des **télégrammes eBUS Vaillant
(`B509`, `B516`) encapsulés dans la radio**.

## Outils

- `tools/exacontrol_decode.py` : décode une capture rtl_433 (clé RTL-SDR).
- `tests/test_protocol.cpp` : tests sur PC du décodage, à partir de trames réelles
  (identifiant réseau anonymisé).

```
g++ -std=c++17 -I components/exacontrol tests/test_protocol.cpp -o test && ./test tests/frames_ok.txt
```

## Contribuer

Les captures d'autres installations (autres modèles Exacontrol, eau chaude, sonde extérieure)
sont les bienvenues : ouvrez une issue avec la sortie de `exacontrol_decode.py`
et ce que vous avez fait sur le thermostat au même moment.
Pensez à masquer votre identifiant réseau.

---

## English summary

ESPHome external component for **Exacontrol** radio room thermostats (Saunier Duval / Vaillant,
868 MHz) using an ESP32 and a **CC1101 868 MHz** module.

- **Listen mode** (default, safe): publishes room temperature, current setpoint,
  temporary override state and end time, boiler clock and link status to Home Assistant.
- **Emulation mode** (experimental): the ESP32 acts as the thermostat and sends setpoints
  to the boiler receiver, checking its acknowledgements.

The radio layer uses the CC1101 defaults (2-FSK, ~38.4 kBd, sync word D391, PN9 whitening,
CRC16) and carries **Vaillant eBUS telegrams (`B509` register writes, `B516` date/time)**.
See `docs/protocole.md` (French) for the frame format and the known registers.

## Licence

MIT
