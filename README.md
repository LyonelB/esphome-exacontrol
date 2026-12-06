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

### Émulation (expérimental)

Voir [`examples/exacontrol-emulation.yaml`](examples/exacontrol-emulation.yaml). Toutes les
10 minutes, comme le vrai thermostat, l'ESP32 lit l'heure de la chaudière, envoie une
température ambiante (prise sur un capteur Home Assistant) et une consigne valable 30 minutes :
consigne « demande » si l'interrupteur **Demande de chauffage** est activé, consigne « repos »
sinon. Cet interrupteur est fait pour être piloté par la fonction « chaudière centrale »
de Versatile Thermostat.

**Mode secours :** si Home Assistant est injoignable plus longtemps que le délai réglé
(30 minutes par défaut), la demande de chauffage est abandonnée et la consigne « repos »
est envoyée. La chaudière garde sa propre protection hors-gel.

Fonctions disponibles dans les lambdas :

```cpp
id(exa).request_datetime();               // lit l'heure de la chaudière (nécessaire avant le reste)
id(exa).send_override(21.5, 30);          // consigne 21,5 °C pendant 30 minutes
id(exa).cancel_override();
id(exa).send_room_temperature(19.2);
```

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
