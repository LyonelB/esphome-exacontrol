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
- `XX` : inconnu (`72`, `80`, `A0` observés, sans lien évident avec la température).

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

## 7. Capturer soi-même

Avec une clé RTL-SDR et [rtl_433](https://github.com/merbanan/rtl_433), au plus près de la
chaudière :

```
rtl_433 -f 868.28M -s 1024k -g 20 -R 0 -X "n=exa,m=FSK_PCM,s=26,l=26,r=1000" | tee capture.txt
python3 tools/exacontrol_decode.py capture.txt
```

## Carte des registres (resynchronisation complète, 2026-12-07)

Après une manipulation du thermostat, le récepteur a renvoyé d'un coup tous ses
registres de 0x0002 à 0x0061 (trames 15 -> 30, cmd 0E). Interprétation provisoire :

| Registre | Valeur observée | Hypothèse |
|---|---|---|
| 0x0005 à 0x000B | `2F 87 87 87 87 87 87` ... `30 84 84 ...` | Programme chauffage, 1 registre par jour, du lundi (0x0005) au dimanche (0x000B), confirmé par l'écran « PROG CHAUFFAGE 19°C → 22:30 » un lundi : heures de bascule en pas de 10 min (0x2F = 7:50, 0x30 = 8:00, 0x84 = 22:00, 0x87 = 22:30), complété par répétition |
| 0x000C à 0x0012 | `10 01 30 01 10 01 ...` | Températures associées aux plages (u16 LE /16 : 0x0110 = 17,0 °C, 0x0130 = 19,0 °C) |
| 0x0014 à 0x001A | `27 33 6C 84 ...` (5 jours), `33 84 ...` (2 jours) | Second programme horaire : 6:30, 8:30, 18:00, 22:00 en semaine, 8:30 à 22:00 le week-end |
| 0x001B à 0x0021 | `00 01 00 01 00 00 00` | Marche/arrêt associés aux plages du second programme |
| 0x0022 | `30 01` | 19,0 °C (consigne confort ?) |
| 0x0023 à 0x0025 | | Modification temporaire (voir plus haut) |
| 0x0028 | `80 01` | 24,0 °C |
| 0x0030 | 14 octets ASCII | Texte libre affiché sur l'écran d'accueil (nom du logement) |
| 0x0032 | `E0 01` | 30,0 °C |
| 0x0040 | `10 03` | 49,0 °C = consigne eau chaude (confirmée par l'écran de la chaudière) |
| 0x0043 à 0x0049 | `24 84 ...` | Programme 6:00 à 22:00 tous les jours (eau chaude ?) |
| 0x004A à 0x0050 | `00 01 00 ...` | Marche/arrêt associés |
| 0x0055, 0x0057 | u32 minutes depuis 2009 | Deux dates en mars 2020 (dernières vacances ?) |
| 0x0058, 0x005C à 0x005E | `C0 00`, `A0 00`, `60 02`, `C0 03` | 12, 10, 38, 60 °C (bornes ou réglages chaudière) |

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
