# Extrait de donnees (simulation Wokwi, version finale du firmware)

- `extrait_serie_simulation.txt` : lignes du moniteur serie (prefixe `m2i2a/equipe09/edge/` retire).
- `telemetrie_simulation.csv` : les messages de telemetrie au format CSV.

Les tensions ont ete abaissees a la main avec le potentiometre `potV` pendant le test :
ce n'est PAS la courbe de decharge d'une batterie et ces donnees ne servent pas a entrainer un modele.
`ts` est l'epoch recue par NTP dans la simulation, `t_ms` le temps depuis le demarrage de la carte.
