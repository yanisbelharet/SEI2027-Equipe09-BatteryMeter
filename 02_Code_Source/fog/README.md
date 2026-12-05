# fog

## Environnement verifie (Jalon 2, tache 2.3)

Test du 05/12/2026 sur un PC Windows : Docker 29.0.1, Docker Compose v2.40.3-desktop.1,
image `eclipse-mosquitto:2`. Le conteneur a demarre et un message de test a ete publie puis relu
(voir `resultat_test_fog.txt`, resultat : REUSSI).

Pour refaire le test (Windows) : demarrer Docker Desktop, puis lancer `tester_fog.bat`.

Limites : test local uniquement. Le broker n'ecoute que sur `127.0.0.1`, sans authentification ;
l'ESP32 simule ne s'y connecte pas.

## A realiser (jalon 3)

Broker definitif avec authentification et controle d'acces (4.1), liaison MQTT avec l'Edge (4.2),
puis les services du Fog. Rien de cela n'est implemente ici.
