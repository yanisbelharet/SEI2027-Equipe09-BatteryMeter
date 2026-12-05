# SEI 2027 - Equipe 09 - Battery Capacity Meter AIoT

Mesure et evaluation de la capacite reelle de cellules Li-ion, architecture Edge / Fog / Cloud.
Module Systemes Embarques et IoT, Master 2 IA appliquee, UMBB.

## Etat (Jalon 2)

| Couche | Etat |
|---|---|
| Edge (ESP32 + FreeRTOS) | Prototype en simulation Wokwi |
| Environnement Fog (Docker + Mosquitto) | Verifie en test local |
| Services Fog, Cloud, IA, MQTT | A realiser |

Simulation Wokwi (projet public) : https://wokwi.com/projects/482521322292156417

## Contenu

| Dossier | Contenu |
|---|---|
| `00_Equipe` | Membres |
| `01_Rapport` | Dossier du Jalon 2 |
| `02_Code_Source` | `edge/` (firmware), `fog/` (test de l'environnement), `cloud/`, `ia/` (a venir) |
| `03_Simulation` | Instructions et preuves (chronogramme, captures) |
| `04_Donnees` | Extrait de donnees de simulation |
| `05_Planification` | Gantt |

Demarrage : voir `02_Code_Source/edge/README.md`.

## Travaux reutilises

Le principe de mesure vient du banc de D. Ghannai (IGEE, Universite de Boumerdes) et du code
`Battery_C_meter_V1.0` (ELECTROHACK_LAB). Leur code n'est pas inclus ici ; le firmware ESP32 a ete reecrit.

## Usage d'outils d'IA (declaration)

Claude (Anthropic) a ete utilise pour l'analyse des documents, la redaction, la programmation
(firmware, composant ADS1115, schema Wokwi), les essais en simulation et la mise en place de ce depot.
