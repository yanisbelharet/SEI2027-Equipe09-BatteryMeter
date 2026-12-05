@echo off
cd /d "%~dp0"
set OUT=resultat_fog.txt
echo Test machine Fog Equipe 09 - %date% %time% > %OUT%
echo [1] Docker >> %OUT%
docker version --format "client {{.Client.Version}} / serveur {{.Server.Version}} {{.Server.Os}}" >> %OUT% 2>&1
if errorlevel 1 goto nodocker
docker compose version >> %OUT% 2>&1
echo [2] Demarrage de Mosquitto >> %OUT%
echo Telechargement et demarrage de Mosquitto, patiente...
docker compose up -d >> %OUT% 2>&1
if errorlevel 1 goto fail
timeout /t 5 /nobreak >nul
echo [3] Message publie puis relu >> %OUT%
docker exec equipe09_mosquitto sh -c "mosquitto_pub -t m2i2a/equipe09/fog/test -m MESSAGE_OK -r && mosquitto_sub -t m2i2a/equipe09/fog/test -C 1 -W 5" >> %OUT% 2>&1
if errorlevel 1 goto fail
docker exec equipe09_mosquitto sh -c "mosquitto_pub -t m2i2a/equipe09/fog/test -r -n" >> %OUT% 2>&1
echo [4] Etat du conteneur >> %OUT%
docker compose ps >> %OUT% 2>&1
docker compose down >> %OUT% 2>&1
echo RESULTAT: REUSSI >> %OUT%
goto end
:nodocker
echo RESULTAT: ECHEC - Docker Desktop n'est pas demarre >> %OUT%
goto end
:fail
echo RESULTAT: ECHEC - voir les lignes ci-dessus >> %OUT%
docker compose down >> %OUT% 2>&1
:end
echo.
type %OUT%
echo.
pause
