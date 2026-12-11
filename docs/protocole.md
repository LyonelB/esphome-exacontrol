# Protocole radio Exacontrol (Saunier Duval / Vaillant, 868 MHz)

Notes de rétro-ingénierie, établies à partir de captures RTL-SDR (rtl_433) d'un thermostat
**Saunier Duval Exacontrol E7R** associé à son récepteur radio, sur une chaudière
**Thema Plus Condens 25-A**. Tout ce qui est marqué *hypothèse* reste à confirmer.

## 1. Couche radio

| Paramètre | Valeur |
|---|---|
| Fréquence | environ 868,287 MHz |
| Modulation | 2-FSK, excursion environ ±20 kHz |
| Débit | environ 38,4 kbit/s (26,3 µs par bit) |
| Préambule | 4 octets `AA` |
| Synchro | `D3 91 D3 91` (mot de synchro par défaut du CC1101, mode 30/32) |
| Longueur | variable, 1er octet = longueur |
| Blanchiment | PN9 (standard CC1101) |
| CRC | CRC16 polynôme 0x8005, init 0xFFFF, calculé sur longueur + données |

Ce sont exactement les réglages par défaut d'une puce **Texas Instruments CC1101**, ce qui permet
de recevoir et d'émettre avec n'importe quel module CC1101 868 MHz.

Le thermostat et le récepteur émettent sur la même fréquence.

## 2. Structure d'une trame

Après le préambule, la synchro et le désembrouillage :

```
LL | N0 N1 N2 N3 | SS DD | B5 SB | CC NN | données (NN octets) | CRC CRC
```

| Champ | Taille | Rôle |
|---|---|---|
| `LL` | 1 | longueur de ce qui suit (hors CRC) |
| `N0..N3` | 4 | identifiant du réseau (appairage), propre à chaque installation |
| `SS` | 1 | adresse source : `30` = thermostat, `15` = récepteur |
| `DD` | 1 | adresse destination |
| `B5` | 1 | commande eBUS principale propre à Vaillant |
| `SB` | 1 | commande secondaire : `09` = registres, `16` = date et heure |
| `CC` | 1 | code de commande (`0E` écriture, `29` synchronisation, `04` date/heure) |
| `NN` | 1 | nombre d'octets de données |

**Il s'agit de télégrammes eBUS encapsulés dans la radio.** `B509` est la commande Vaillant
de lecture/écriture de registres, et `0x15` est l'adresse eBUS sous laquelle un thermostat
Vaillant/Saunier Duval se présente habituellement à la chaudière. Le récepteur radio sert donc de
relais : le thermostat écrit ses registres dans le récepteur, et la chaudière les lit sur l'eBUS.

La configuration open source d'[ebusd](https://github.com/john30/ebusd-configuration)
(fichier `15.e7f`, ExaCONTROL E7 radio) confirme ce principe (`B509 0D` lecture, `B509 0E`
écriture), mais les numéros de registres observés ici sont différents.

## 3. Écriture d'un registre (thermostat vers récepteur)

```
… 30 15 | B5 09 | 0E NN | 0E RR RR valeur…
```

Données : `0E`, numéro de registre sur 2 octets (poids faible en premier), puis la valeur.

### Accusé de réception (récepteur vers thermostat)

```
… 15 30 | B5 09 | 0E NN | RR RR valeur… SS
```

Le récepteur renvoie le registre et la valeur, suivis d'un octet d'état (`8F`, `0F`, `01`, `E4`
observés, signification inconnue). Sans accusé, le thermostat répète sa trame.

### Registres identifiés

| Registre | Type | Signification |
|---|---|---|
| `0x0023` | u8 | modification temporaire active (`01`) ou non (`00`) |
| `0x0024` | temp | consigne en cours (programme ou modification temporaire) |
| `0x0025` | u32 | fin de validité de la consigne, en minutes depuis le 01/01/2009 00:00 (heure locale) |
| `0x0038` | u8 | toujours `00` jusqu'ici, envoyé à la fin d'une modification |
| `0x003A` | temp + u8 | température ambiante mesurée par le thermostat, suivie de `00` |
| `0x0005` | ? | *hypothèse* : programme horaire (`2F 87 87 …`, pas de 10 minutes ?) |
| `0x000C` | temp × 7 | *hypothèse* : températures par jour ou par créneau (`10 01` = 17 °C, `30 01` = 19 °C) |

**temp** : entier signé 16 bits, poids faible en premier, en 1/16 °C (type eBUS D2C).
Exemple : `58 01` = 0x0158 = 344 / 16 = **21,5 °C**.

**u32 minutes** : `BE E3 8F 00` = 9 430 974 minutes après le 01/01/2009 = **06/12/2026 13:50**.

## 4. Date et heure

Le thermostat demande l'heure au récepteur :

```
… 30 15 | B5 16 | 04 01 | 04
```

Le récepteur répond (champs en BCD) :

```
… 15 30 | B5 16 | 04 10 | 00 ss mm hh JJ MM js AA | 04 00 00 00 72 00 00 00
```

Exemple : `00 00 20 15 06 12 06 26` = 15:20:00 le 06/12/2026, jour de semaine 6 (dimanche si
lundi = 0).

Les 8 octets suivants : `TT 00 00 00 XX 00 00 00`.

- **`TT` = température extérieure en degrés entiers (signé)**, relayée par le récepteur
  depuis la sonde extérieure radio. Observé le 06-07/12/2026 : `04` l'après-midi (environ
  4 °C), `03` le soir (3 °C affichés par le thermostat), `02` le lendemain matin.
- `XX` : **ne reflète pas l'état de la chaudière**. Sur 30 heures (07/12/2026), il reste fixe
  pendant des heures (`CF` de 14:10 à 17:51, chauffe ou pas) et change juste après chaque
  modification de réglage (modification temporaire, programme, eau chaude, absence, date).
  Le 07-08/12, sans aucune manipulation, il passe de `89` à `69` à 22:30 (passage en éco,
  17 °C) et revient à `89` à 07:50 (confort, 19 °C). La nuit précédente : `80` en éco, `A0` en
  confort. L'écart vaut toujours 0x20 = 32, soit 2 °C en 1/16 °C, exactement l'écart entre les
  deux consignes. *Hypothèse* : octet bas d'une valeur liée à la consigne en cours du récepteur,
  plus un décalage qui change à chaque modification de réglage. Confirmé le 09/12 : passage de
  `69` à `89` entre 07:54 et 08:04, alors que le programme du mercredi bascule à 8h00 (contre
  7h50 le lundi et le mardi). L'octet suit donc la plage appliquée par le récepteur.
- Pendant 27 heures sans manipulation, le thermostat n'a envoyé que la demande d'heure et la
  température ambiante : aucune consigne aux changements de plage. C'est le récepteur qui
  applique le programme.
- Les octets à `00` pourraient porter les codes défaut de la chaudière (la notice indique que le
  thermostat affiche des messages de la chaudière) : à vérifier lors d'un défaut.

**L'horloge du récepteur (donc de la chaudière) fait foi.** Après un redémarrage, le thermostat
perd la date : on l'a vu annoncer une fin de validité au « 06/12/2009 22:50 » avant de
recevoir l'heure du récepteur. Les heures de fin (registre `0x0025`) doivent donc être
calculées à partir de l'heure fournie par le récepteur.

## 5. Déroulement observé

**Cycle automatique, toutes les 10 minutes :**

1. thermostat : demande de date/heure (`B516`)
2. récepteur : date/heure
3. thermostat : écriture `0x003A` (température ambiante)
4. récepteur : accusé de réception

Le thermostat renvoie aussi régulièrement la consigne en cours (`0x0024`) avec une fin de
validité glissante (`0x0025`, environ 10 minutes plus tard), même sans action de l'utilisateur.
Aux changements de plage du programme horaire, il envoie la nouvelle consigne (exemple :
17,0 °C à 22:36, juste après le passage en éco programmé à 22:30).

**Sans réponse du récepteur**, le thermostat répète ses trames, passe à un cycle de
**5 minutes**, et peut relancer la rafale de resynchronisation. Il revient à 10 minutes dès
que le récepteur répond.

**Modification temporaire sur le thermostat :** `0x0024` (consigne), `0x0023 = 01`, `0x0025`
(fin), `0x0038 = 00`, chacune acquittée.

**Annulation :** `0x0023 = 00`, `0x0038 = 00`.

**Redémarrage du thermostat** (piles, faux contact) : rafale de trames `B509 29 03 29 RR 00`
pour une trentaine de registres (`02` à `60`). *Hypothèse* : relecture de la configuration
stockée dans le récepteur. Les réponses n'ont pas encore été capturées.

**Portée.** Le récepteur émet beaucoup plus faiblement que le thermostat. Avec une clé
RTL-SDR, ses réponses ne sont captées qu'à moins d'un mètre du boîtier récepteur. Un
émulateur (ESP32 + CC1101) doit donc être installé tout près du récepteur pour entendre
ses accusés de réception.

**Octet d'état des accusés de réception.** Valeurs observées : `00`, `01`, `0F`, `78`, `8F`,
`E4`. Signification inconnue.

## 6. Reste à étudier

- l'eau chaude sanitaire (réglages et registres correspondants) ;
- la sonde extérieure : sa valeur arrive au thermostat dans la réponse date/heure (octet `TT`), à confirmer sur une plus grande plage de températures, y compris négatives ;
- les réponses à la rafale `29` après un redémarrage ;
- le comportement du récepteur après une coupure de courant de la chaudière ;
- le comportement du récepteur quand le thermostat ne répond plus (mode secours ?).

### Test : thermostat muet pendant une modification temporaire (07/12/2026)

Modification à 22 °C jusqu'à 18:40, piles du thermostat retirées à 18:20.

- Le récepteur n'émet plus rien : il ne parle que pour répondre au thermostat.
- 18:27 et 18:35 : la chaudière chauffe toujours (flamme, départ 54 °C). Le récepteur garde
  la consigne sans le thermostat.
- 18:44 : plus de demande de chauffe (départ affiché 10 °C), alors que le programme (19 °C)
  est sous la température de la pièce.

L'arrêt se situe entre 18:35 et 18:44. Il peut venir de l'heure de fin (18:40) appliquée par
le récepteur, ou d'un délai d'environ 20 minutes sans nouvelles du thermostat, qui tombe aussi
vers 18:40. À départager avec une heure de fin plus lointaine.

## Sonde extérieure radio

D'après un retour d'expérience sur le forum Futura-Sciences (sonde Saunier Duval sans fil,
identique à la Vaillant VR21 sans le récepteur d'heure DCF77) : microcontrôleur PIC16F916,
émetteur-récepteur **CC1101** (dont le capteur de température interne sert de mesure), pile
rechargeable d'environ 3 V et panneau solaire, quartz 32,768 kHz (panne connue). L'appairage se
lance depuis le récepteur de la chaudière, puis avec le bouton au dos de la sonde (la LED verte
clignote environ 30 s).

Elle dialogue avec le récepteur, pas avec le thermostat. Aucune trame venant d'une autre adresse
que `30` ou `15` n'a été captée en 30 heures d'écoute à 868,28 MHz : la sonde émet peut-être sur
un autre canal ou à un autre débit, ou trop faiblement pour la clé placée près du récepteur. Le
thermostat ne reçoit la température extérieure qu'en degrés entiers, dans la réponse horaire.

## 7. Capturer soi-même

Avec une clé RTL-SDR et [rtl_433](https://github.com/merbanan/rtl_433), au plus près de la
chaudière :

```
rtl_433 -f 868.28M -s 1024k -g 20 -R 0 -X "n=exa,m=FSK_PCM,s=26,l=26,r=1000" | tee capture.txt
python3 tools/exacontrol_decode.py capture.txt
```

## Carte des registres

**Les numéros de registres radio sont ceux de l'Exacontrol E7 C filaire**, documentés dans
[ebusd-configuration](https://github.com/john30/ebusd-configuration) (fichier
`src/vaillant/15.e7c.tsp`, ou `archived/en/vaillant/15.e7c.csv`). Le thermostat radio parle
donc au récepteur exactement comme la version filaire parle à la chaudière. Les types eBUS
correspondent aussi : `TTM` = heure par pas de 10 minutes, `DTM` = minutes depuis le
01/01/2009, `temp` = 1/16 °C.

Colonne « Observé » : valeurs relevées le 07/12/2026 (relectures complètes et manipulations).

| Reg. | Nom ebusd (E7 C) | Observé | Confirmé |
|---|---|---|---|
| 0x02 | HeatingScheduleEnable (Chauffage > Programme) | `01` ON / `00` OFF | oui (10/12, capté par l'ESP32) |
| 0x03 | HeatingEnable (chauffage ON) | `00` OFF / `01` ON | oui (07/12 17:56) |
| 0x04 | ? | `00` | non |
| 0x05 à 0x0B | Monday..SundayHeatingTime (TTM ×7) | `2F 87 87…` = 7h50, 22h30 | oui (écran) |
| 0x0C à 0x12 | Monday..SundayHeatingTemp (temp ×7) | 17, 19, 17… °C | oui (écran) |
| 0x13 à 0x21 | absent de ebusd | programme **rafraîchissement** (horaires 0x14 à 0x1A, marche/arrêt 0x1B à 0x21) | oui : identique au réglage usine de la notice |
| 0x22 | HeatingTempSet : température constante quand le programme chauffage est OFF (notice §7.7) | 19,0 °C | oui (10/12 : réglée sur le thermostat programme OFF) |
| 0x23 | HeatingOverrideEnable | `01`/`00` | oui |
| 0x24 | HeatingOverrideTemp | 20,0 °C | oui |
| 0x25 | HeatingOverrideEndTime (DTM) | 07/12 14:00 | oui |
| 0x26 à 0x29 | absents de ebusd | `00`, `00`, 24,0 °C, `00000000` | 0x28 = consigne rafraîchissement (24 °C, valeur conseillée par la notice) ; 0x26, 0x27, 0x29 = sans doute modif. tempor. rafraîchissement |
| 0x2A | KeyboardLockEnable | `00` | nom seul |
| 0x2B | Contrast | `03`, puis `00` | oui (menu Écran, 07/12 18:07) |
| 0x2C | Brightness | `03`, puis `04` | oui (menu Écran, 07/12 18:07) |
| 0x2D | DateFormat | `01` → `00` au passage en `2026.12.07` | oui |
| 0x2E | TimeDate (DTM) | 07/12/2026 13:21 au réglage de la date | oui |
| 0x2F | Weekday | `00` = lundi | oui |
| 0x30 | RoomName (14 caractères) | texte de l'écran d'accueil | oui |
| 0x31 | Language | `02` = français | oui |
| 0x32 | RoomTempMaxAllowed | 30,0 °C | nom seul |
| 0x33 | RoomTempCorr | 0 | nom seul |
| 0x36 | OutsideTempCorr | 0 | nom seul |
| 0x38 | absent de ebusd | `00`, envoyé avec chaque modification | non |
| 0x39 | RoomTempCorrFact | 0 | nom seul |
| 0x3A | RoomTemp | température ambiante | oui |
| 0x40 | DHWTempSet (consigne eau chaude) | 49 → 50 → 49 °C | oui (07/12 17:55) |
| 0x41 | DHWEnable | `00` OFF / `01` ON | oui (07/12 17:54) |
| 0x42 | DHWScheduleEnable | `00` | nom seul |
| 0x43 à 0x49 | Monday..SundayDHWTime (TTM ×7) | 6h00, 22h00 | nom seul |
| 0x4A à 0x50 | Monday..SundayDHWState (onoff ×7) | `00 01 00…` | nom seul |
| 0x51 | DHWOverrideEnable | `00` | nom seul |
| 0x52 | DHWOverrideState | `00` | nom seul |
| 0x53 | DHWOverrideEndTime (DTM) | 0 | nom seul |
| 0x54 | VacationEnable | `01` / `00` | oui (07/12 17:58) |
| 0x55 | VacationStartTime (DTM) | 08/12/2026 18:01 | oui |
| 0x56 | absent de ebusd | `01`, envoyé avec l'absence (« Eau chaude pendant absence : OFF » ?) | non |
| 0x57 | VacationEndTime (DTM) | 09/12/2026 18:00 | oui |
| 0x58 | VacationTempSet | 12,0 °C | oui (écran) |
| 0x59 à 0x5B | absents de ebusd | `00`, `00`, `01` | non |
| 0x5C | HeatCurve (÷100) | 160 = 1,60 | nom seul |
| 0x5D | absent de ebusd | 38,0 °C | minimum de la consigne eau chaude (notice : 38 à 60 °C) |
| 0x5E | DHWTempMaxAllowed | 60,0 °C | nom seul |
| 0x5F | DHWScheduleOptEnable | `00` | nom seul |
| 0x60 | DHWOptEnable | `01` | nom seul |
| 0x61 | MaintenanceTel (13 caractères) | `FF`… (vide) | nom seul |

**Notice d'emploi ExaControl E7R B (0020094545_03, 06/2011)**, points utiles :
- programme : 7 plages maximum par jour à partir de 00:00 ; les 7 horaires sont les fins de
  plage, les 7 températures celles des plages ; les horaires inutilisés répètent le dernier ;
- chauffage ON + programme OFF = température constante (0x22) ; chauffage OFF = pas de chauffage ;
- hors-gel : chauffage si la pièce passe sous 5 °C ou l'extérieur sous 3 °C ;
- absence : 12 °C proposés si le chauffage est actif, 5 °C sinon ; eau chaude coupée ;
- « Si les piles ne sont pas remplacées à temps, le générateur fonctionne sans prendre en compte
  le thermostat d'ambiance » : un mode secours existe, à caractériser (délai, réglages utilisés) ;
- l'écran affiche des messages venant de la chaudière (pression, réinitialisation, téléphone de
  maintenance) : ils doivent transiter par radio, pas encore identifiés (piste : l'octet inconnu
  de la réponse horaire) ;
- « À propos » (zone, type, version) n'est pas transmis par radio.

**Thermostat testé** : ExaControl E7R, version 2.3, zone 1 (menu « À propos »). Le
réglage de l'heure dans le menu Paramètres produit l'échange `B5 16 00` (écriture de la date).

**Octet d'état des accusés de réception** : ce n'est pas un état. Il reprend l'octet qui se
trouvait à cette position dans la trame précédente (reste du tampon d'émission du récepteur).
Exemple : après l'accusé `25 00 58 EA 8F 00`, l'accusé suivant d'un registre d'un octet se
termine par `EA`, celui d'un registre de deux octets par `8F`. Il faut l'ignorer.

Autres éléments tirés d'ebusd-configuration :
- `B5 16` est la diffusion Vaillant de la date et de l'heure : `00`, heure (s, min, h), date
  (jour, mois, jour de semaine, année), ce qui correspond exactement aux 8 premiers octets de la
  réponse du récepteur. ebusd définit aussi `B5 16` + `01` = température extérieure.
- `B5 09 29` est la notification passive d'un registre (modèle « u » de `_templates.tsp`, avec
  2 octets ignorés), ce qui explique le format particulier des relectures.
- `15.e7f_2.tsp` (« Thermolink P ») reprend la même numérotation que l'E7 C et ajoute des
  options au-delà de 0x61 : 0x6B à 0x6E (options, préchauffage, courbe de chauffe auto), 0x6F
  et 0x70 (alarme maintenance), 0x72 (correction auto de l'heure), 0x73 et 0x74.

ebusd liste aussi des registres que la relecture n'a pas envoyés : 0x3B DisplayedRoomTemp,
0x3C OutsideTemp, 0x6B à 0x75 (options, courbe de chauffe auto, alarme maintenance), 0x7A à
0x87 (programme de bouclage sanitaire).

### Horloge du thermostat

Après un redémarrage, le thermostat affiche la bonne date et la bonne heure mais
l'année 2009. Il code donc la fin de modification temporaire (0x0025) avec une
date en 2009. Seule l'heure du jour (minutes modulo 1440) est fiable.

### Relecture après changement de date (cmd 29)

Quand on règle la date sur le thermostat, il écrit l'heure dans le récepteur
(`B516 00 08 00 ss mm hh JJ MM js AA`), écrit `0x002D = 00`, puis le récepteur renvoie ses
registres avec la commande `29` : `B509 29 NN RR RR valeur`. **Ici la valeur est en
poids fort d'abord** (`24 00 01 30` = 19,0 °C, `25 00 00 07 7B C8`), et seuls les premiers
octets sont significatifs (le reste ressemble à un tampon non effacé). Le changement de date
a aussi mis fin à la modification temporaire (`0x0023 = 00`, puis `0x0038 = 00`).

### Écritures reprises par l'émulation

Séquences reproduites telles qu'observées sur le thermostat (chaque trame attend son accusé) :

| Action | Trames |
|---|---|
| Modification temporaire | `0x24` consigne, `0x23 = 01`, `0x25` fin, `0x38 = 00` |
| Annulation | `0x23 = 00`, `0x38 = 00` |
| Chauffage ON/OFF, eau chaude ON/OFF, consignes | le registre, puis `0x38 = 00` |
| Programme | les horaires (`0x05` à `0x0B`, ou `0x43` à `0x49`) des jours concernés, puis les valeurs (`0x0C` à `0x12`, ou `0x4A` à `0x50`), puis `0x38 = 00` |
| Absence | `0x55` début, `0x54 = 01`, `0x56 = 01`, `0x57` fin, `0x58` température |
| Fin d'absence | `0x54 = 00` |
| Horloge | `B516 00 08 00 ss mm hh JJ MM js AA` (réponse du récepteur inconnue), puis demande d'heure |

Hypothèses non vérifiées : un programme d'une seule plage est codé avec 24:00 comme horaire ;
la relecture d'un registre se fait comme la rafale du thermostat (`B509 29`, données
`29 RR RR`).

## 8. Mise en service de l'ESP32 + CC1101 (09/12/2026)

Premier montage en écoute (ESP32 DevKit + module CC1101 868 MHz, composant ESPHome
`esphome-exacontrol`), branché en USB près de la chaudière.

- **Réglages radio du CC1101 confirmés** : 868,287 MHz, 2-FSK, 38,4 kBd, excursion 20 kHz,
  filtre 135 kHz. Toutes les trames du thermostat et du récepteur sont reçues avec un CRC valide.
- **Niveau reçu** : thermostat à -45 dBm à 40 cm, -50 à -68 dBm à sa place habituelle ; les
  accusés du récepteur sont captés quand l'ESP32 est près de la chaudière (« Liaison récepteur »).
- **Décalage de fréquence** : environ +33 kHz entre le quartz du module et l'émetteur. Il reste
  dans le filtre ; à corriger si la portée manque en émission.
- **Trames invalides** : rares (une en une heure), sans conséquence.
- **Diagnostic câblage** : un identifiant de puce `0x0F0F` au lieu de `0x0014` signifie que le
  CC1101 ne reçoit que des zéros sur MOSI (il renvoie alors son octet d'état « repos, 15 places »).
- **Réglages captés** en parcourant les menus du thermostat : programme de chaque jour, chauffage
  et programme ON, eau chaude ON à 49 °C, absence (dates et 13 °C proposés par défaut). Ils sont
  gardés en mémoire flash par l'ESP32.
- **Pas de programme eau chaude** sur cet E7R : les registres 0x42 à 0x50 ne sont jamais envoyés.
  La température constante (0x22) n'est envoyée que lorsqu'on la règle (programme OFF).
- **Annulation d'une modification temporaire** : seul `0x23 = 00` part ; la dernière consigne
  (0x24) reste celle de la modification jusqu'au prochain envoi du thermostat.
- **Température extérieure** : l'octet `TT` de la réponse date/heure est confirmé (12 °C).
- **Cohabitation USB** : la clé Zigbee Sonoff (CP210x) et l'ESP32 (CP2102) se disputent
  `/dev/ttyUSB0` ; Zigbee2MQTT doit utiliser le chemin `/dev/serial/by-id/…`.
- **Cohabitation radio (hypothèse à confirmer)** : la clé RTL-SDR, posée à côté de l'ESP32, a
  cessé de capter le thermostat dès qu'il a été remis à sa place, sans erreur dans rtl_433.
  Le CC1101 en réception rayonne faiblement près de 868 MHz ; à vérifier en éloignant l'ESP32.
- **Programme OFF/ON et température constante (10/12)** : séquence captée `0x02 = 00`, `0x22`
  (18,5 puis 19,0 °C, une écriture par appui), `0x02 = 01`, chacune acquittée. Aucune écriture
  `0x38` ni `0x24` n'a été vue : le récepteur applique seul la température constante, comme le
  programme. Octet `XX` de la réponse horaire à 18:32 : `4D` (température extérieure `0D` = 13 °C).
- **Envoi anticipé de la température (hypothèse, 11/12)** : à deux reprises (08:17 et 12:46), le
  thermostat a envoyé avant la fin de son cycle de 10 minutes, puis a repris un cycle de 10
  minutes à partir de cet envoi. Les deux fois, la température ambiante avait monté d'environ
  0,3 °C depuis l'envoi précédent. Le thermostat enverrait donc dès un écart d'environ 0,3 °C.
