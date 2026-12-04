# Equipe 09 - Battery Capacity Meter - noeud Edge (prototype Jalon 2)

Prototype de simulation du noeud Edge (ESP32 + FreeRTOS) sur Wokwi. Fonctionne sans materiel.

## Fichiers

| Fichier | Role |
|---|---|
| `sketch.ino` | Firmware ESP32 (4 taches FreeRTOS, files, mutex, timer, interruptions) |
| `diagram.json` | Schema de cablage Wokwi |
| `ads1115.chip.json`, `ads1115.chip.c` | Modele simplifie de l'ADS1115 (absent des composants Wokwi) |
| `libraries.txt` | Bibliotheques Arduino |

## Lancer la simulation

Projet public pret a lancer : https://wokwi.com/projects/482521322292156417

Pour le reconstruire a partir des fichiers :

1. Ouvrir https://wokwi.com/projects/new/esp32.
2. Remplacer le contenu de `sketch.ino` et de `diagram.json`.
3. Ajouter les fichiers `ads1115.chip.json`, `ads1115.chip.c` et `libraries.txt`.
4. Cliquer sur le bouton de demarrage (la premiere compilation prend 1 a 3 minutes).

## Commandes

| Action | Moniteur serie | Bouton |
|---|---|---|
| Demarrer le test | `s` | vert (demarrer / arreter) |
| Arreter le test | `x` | vert |
| Remise a zero | `r` | rouge |
| Afficher les metriques temps reel | `m` | - |
| Capturer 2,2 s de trace (chronogramme) | `t` | - |

## Reglages des entrees simulees

- Potentiometre `potV` (A0) : tension cellule = position x 3,3 V x 2 (valeur 590/1023 = 3,81 V).
- Potentiometre `potI` (A1) : courant = position x 3,3 V / 1 ohm (valeur 155/1023 = 500 mA).
- Capteur `temp` : temperature DS18B20 reglable en cours de simulation.

## Cablage

| Signal | Broche ESP32 |
|---|---|
| I2C SDA / SCL (ADS1115 0x48, OLED 0x3C) | 21 / 22 |
| DS18B20 (resistance de tirage 4,7 kohm) | 4 |
| Commande de charge (MOSFET, representee par une LED) | 26 |
| Bouton demarrer / arreter | 18 |
| Bouton remise a zero | 19 |

## Sorties serie

Chaque ligne est `topic {json}`, avec les topics `m2i2a/equipe09/edge/{telemetrie,etat,fenetre,soh}`.
Ce prototype ecrit sur le port serie ; la publication MQTT est prevue au Jalon 3.
`ts` (epoch NTP) vaut 0 tant que l'heure reseau n'est pas disponible ; `t_ms` est toujours present.

## Preuves

Chronogramme (`trace_chronogramme.csv`, `chronogramme.png`) et captures dans `03_Simulation/preuves/` ;
extrait de donnees dans `04_Donnees/` (`telemetrie_simulation.csv`).

## Limites de la simulation

- Les tensions et le courant viennent de potentiometres : pas de modele de batterie, le courant
  ne depend pas de l'etat de la sortie de charge.
- L'ADS1115 est un modele simplifie : conversions simple-voie, sans bruit, sans temps de conversion.
- Les durees mesurees en simulation sont indicatives et different d'une carte reelle.
- Aucune mesure sur batterie reelle n'a ete faite avec ce firmware.

## Origine

Le montage materiel de reference vient du banc de D. Ghannai (IGEE, Boumerdes) et du code
`Battery_C_meter_V1.0` (ecran d'accueil « ELECTROHACK_LAB ») pour Wemos D1 Mini.
Le firmware ESP32 de ce dossier a ete reecrit.

## Usage d'outils d'IA (declaration)

Claude (Anthropic) a ete utilise pour rediger le firmware, le modele de composant ADS1115,
le schema Wokwi et ce fichier, et pour executer les essais en simulation.
