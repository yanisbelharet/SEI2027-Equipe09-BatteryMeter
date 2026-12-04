/*
 * Equipe 09 - M2 I2A, UMBB - Systemes Embarques et IoT 2026-2027
 * Battery Capacity Meter AIoT - Jalon 2 : noeud Edge (ESP32 + FreeRTOS)
 *
 * Origine du principe de mesure (charge active + ADS1115 + shunt 1 ohm) :
 * banc "Battery Capacity Meter" de D. Ghannai (IGEE, Universite de Boumerdes),
 * dont le code porte la mention ELECTROHACK_LAB. Ce firmware ESP32 est reecrit.
 *
 * Taches    : Acquisition (10 Hz) -> Traitement -> Communication ; Affichage
 * Echanges  : files qRaw, qSample, qCmd ; mutex I2C et mutex d'etat
 * Temps reel: timer periodique 100 ms + interruption des boutons
 * Sorties   : lignes "topic {json}" sur la liaison serie (MQTT au jalon 3)
 *
 * Commandes serie : s = demarrer, x = arreter, r = remise a zero, m = metriques
 */
#include <Wire.h>
#include <WiFi.h>
#include <time.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_ADS1X15.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include "esp_timer.h"

#define USE_NTP 1   // 1 : horodatage reel via le Wi-Fi simule "Wokwi-GUEST"

// ---------- Broches ----------
const int PIN_SDA = 21, PIN_SCL = 22;
const int PIN_DS18B20 = 4;
const int PIN_LOAD = 26;          // commande de la charge (LED en simulation)
const int PIN_BTN_RUN = 18;       // demarrer / arreter
const int PIN_BTN_RST = 19;       // remise a zero

// ---------- Parametres de mesure et de securite ----------
const float DIVIDER   = 2.0f;     // pont diviseur sur la tension de la cellule
const float R_SHUNT   = 1.0f;     // ohm
const float V_CUT     = 3.00f;    // fin de decharge (V)
const float V_START   = 3.20f;    // demarrage refuse en dessous
const float V_FULL    = 4.10f;    // SoH valide seulement si le test part d'une cellule chargee
const float I_MAX     = 1.30f;    // A : 1,69 W dans un shunt de 2 W
const float T_MAX     = 60.0f;    // degC
const float Q_NOM_MAH = 4800.0f;  // capacite nominale de la cellule testee

const uint32_t TICK_MS = 100;     // periode d'acquisition
const int      TICKS_PER_SAMPLE = 10;   // 1 echantillon publie par seconde
const int      CONFIRM = 3;       // lectures consecutives avant coupure
const uint32_t WINDOW_S = 180;    // fenetre initiale pour l'estimation du SoH

#define TOPIC_BASE "m2i2a/equipe09/edge/"

// ---------- Types ----------
enum State : uint8_t { VEILLE, TEST, TERMINE, DEFAUT };
enum Cmd   : uint8_t { CMD_TOGGLE, CMD_START, CMD_STOP, CMD_RESET };
const char *STATE_NAME[] = { "veille", "test", "termine", "defaut" };

struct RawFrame { int64_t t_us; float v_cell; float i_a; float temp_c; };

struct Sample {
  uint32_t seq;
  time_t   ts;          // epoch (0 si pas d'heure NTP)
  uint32_t t_ms;        // ms depuis le demarrage
  float    v, i, temp, q_mah;
  float    v_n, i_n, t_n;   // grandeurs normalisees
  State    state;
};

struct Event {            // evenements ponctuels : etat, fenetre, soh
  uint8_t type;
  char    json[200];
};
enum { EV_ETAT, EV_FENETRE, EV_SOH };
const char *EV_TOPIC[] = { TOPIC_BASE "etat", TOPIC_BASE "fenetre", TOPIC_BASE "soh" };

// ---------- Objets ----------
Adafruit_ADS1115 ads;
Adafruit_SSD1306 oled(128, 64, &Wire, -1, 400000, 400000);
OneWire oneWire(PIN_DS18B20);
DallasTemperature ds(&oneWire);

QueueHandle_t qRaw, qSample, qCmd, qEvent;
SemaphoreHandle_t mtxI2C, mtxView;
TaskHandle_t hAcq, hProc, hCom, hDisp;
esp_timer_handle_t tickTimer;

Sample view = {};           // derniere valeur, lue par l'affichage (mutex mtxView)
bool oledOk = false;

// Metriques (commande 'm')
volatile uint32_t lostRaw = 0, lostSample = 0, missedTicks = 0;
volatile uint32_t maxAcqUs = 0, maxProcUs = 0, maxComUs = 0, maxDispUs = 0, maxJitterUs = 0;

// ---------- Timer et interruptions ----------
// ---------- Trace d'execution pour le chronogramme (commande serie 't') ----------
struct Trace { uint8_t task; uint32_t start_us, dur_us; };
const int TRACE_MAX = 160;
const int64_t TRACE_US = 2200000;           // fenetre de capture : 2,2 s
const char *TASK_NAME[] = { "acq", "trait", "com", "affich" };
Trace traceBuf[TRACE_MAX];
volatile int traceN = 0;
volatile int64_t traceT0 = 0;               // 0 : capture inactive
portMUX_TYPE traceMux = portMUX_INITIALIZER_UNLOCKED;

void traceAdd(uint8_t task, int64_t t0) {   // a appeler en fin d'activation
  int64_t origin = traceT0, t1 = esp_timer_get_time();
  if (!origin || t0 < origin || t0 - origin > TRACE_US) return;
  portENTER_CRITICAL(&traceMux);
  if (traceN < TRACE_MAX) { traceBuf[traceN] = { task, (uint32_t)(t0 - origin), (uint32_t)(t1 - t0) }; traceN++; }
  portEXIT_CRITICAL(&traceMux);
}

void onTick(void *) { xTaskNotifyGive(hAcq); }

// Anti-rebond : chaque front (CHANGE) relance un temporisateur logiciel de 30 ms ;
// l'etat du bouton n'est lu qu'une fois le contact stable. Un seul ordre par appui.
TimerHandle_t tmrBtn[2];
const int BTN_PIN[2] = { PIN_BTN_RUN, PIN_BTN_RST };

void IRAM_ATTR isrButton(void *arg) {
  BaseType_t woken = pdFALSE;
  xTimerResetFromISR(tmrBtn[(intptr_t)arg], &woken);
  if (woken) portYIELD_FROM_ISR();
}
void onButtonStable(TimerHandle_t t) {
  static bool down[2] = { false, false };
  int id = (intptr_t)pvTimerGetTimerID(t);
  bool pressed = digitalRead(BTN_PIN[id]) == LOW;
  if (pressed && !down[id]) {
    Cmd c = (id == 0) ? CMD_TOGGLE : CMD_RESET;
    xQueueSend(qCmd, &c, 0);
  }
  down[id] = pressed;
}

// ---------- Tache 1 : acquisition des 3 capteurs ----------
void taskAcquisition(void *) {
  float temp = NAN;
  int tick = 0;
  int64_t previous = 0;
  ds.requestTemperatures();                 // conversion non bloquante
  for (;;) {
    uint32_t n = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (n > 1) missedTicks += n - 1;
    int64_t t0 = esp_timer_get_time();
    if (previous) {
      uint32_t jitter = (uint32_t) llabs((t0 - previous) - (int64_t)TICK_MS * 1000);
      if (jitter > maxJitterUs) maxJitterUs = jitter;
    }
    previous = t0;

    RawFrame f;
    f.t_us = t0;
    xSemaphoreTake(mtxI2C, portMAX_DELAY);
    ads.setGain(GAIN_ONE);                  // +/-4,096 V : tension / 2
    f.v_cell = ads.computeVolts(ads.readADC_SingleEnded(0)) * DIVIDER;
    ads.setGain(GAIN_TWO);                  // +/-2,048 V : shunt
    f.i_a = ads.computeVolts(ads.readADC_SingleEnded(1)) / R_SHUNT;
    xSemaphoreGive(mtxI2C);
    if (f.i_a < 0) f.i_a = 0;

    // DS18B20 : conversion de 750 ms, on lit la precedente puis on relance
    if (++tick >= TICKS_PER_SAMPLE) {
      tick = 0;
      float t = ds.getTempCByIndex(0);
      temp = (t <= DEVICE_DISCONNECTED_C) ? NAN : t;
      ds.requestTemperatures();
    }
    f.temp_c = temp;

    if (xQueueSend(qRaw, &f, 0) != pdTRUE) lostRaw++;
    uint32_t dt = (uint32_t)(esp_timer_get_time() - t0);
    if (dt > maxAcqUs) maxAcqUs = dt;
    traceAdd(0, t0);
  }
}

// ---------- Outils du traitement ----------
float median5(float *buf, int count) {
  float s[5];
  for (int k = 0; k < count; k++) s[k] = buf[k];
  for (int a = 1; a < count; a++) {          // tri par insertion
    float x = s[a]; int b = a - 1;
    while (b >= 0 && s[b] > x) { s[b + 1] = s[b]; b--; }
    s[b + 1] = x;
  }
  return s[count / 2];
}
float clamp01(float x) { return x < 0 ? 0 : (x > 1 ? 1 : x); }
time_t nowEpoch() { time_t t = time(nullptr); return t > 1700000000 ? t : 0; }

void sendEvent(uint8_t type, const char *json) {
  Event e; e.type = type;
  strlcpy(e.json, json, sizeof(e.json));
  xQueueSend(qEvent, &e, 0);
}
void announceState(State s, const char *reason) {
  char b[160];
  snprintf(b, sizeof(b), "{\"etat\":\"%s\",\"cause\":\"%s\",\"ts\":%ld,\"t_ms\":%lu}",
           STATE_NAME[s], reason, (long)nowEpoch(), (unsigned long)millis());
  sendEvent(EV_ETAT, b);
}

// ---------- Tache 2 : traitement (filtrage, securite, comptage de Coulomb) ----------
void taskProcessing(void *) {
  float vBuf[5], iBuf[5];
  int head = 0, count = 0, tick = 0;
  int nLowV = 0, nHighI = 0, nHighT = 0, nSensor = 0;
  State state = VEILLE;
  double qMah = 0;
  float sumV = 0, sumI = 0;
  float v = 0, i = 0, temp = NAN;
  int64_t prevUs = 0, testStartUs = 0;
  float vStart = 0, vFirst = 0, iSumWin = 0, tMaxWin = -100;
  uint32_t nWin = 0, seq = 0;
  bool windowSent = false;
  RawFrame f;

  auto setState = [&](State s, const char *reason) {
    state = s;
    digitalWrite(PIN_LOAD, s == TEST ? HIGH : LOW);
    announceState(s, reason);
  };

  for (;;) {
    if (xQueueReceive(qRaw, &f, portMAX_DELAY) != pdTRUE) continue;
    int64_t t0 = esp_timer_get_time();

    // 1) Filtre median sur 5 points (supprime les pics isoles)
    vBuf[head] = f.v_cell; iBuf[head] = f.i_a;
    head = (head + 1) % 5; if (count < 5) count++;
    v = median5(vBuf, count);
    i = median5(iBuf, count);
    temp = f.temp_c;

    // 2) Commandes (boutons ou liaison serie) : seul ce bloc change d'etat
    Cmd c;
    while (xQueueReceive(qCmd, &c, 0) == pdTRUE) {
      if (c == CMD_TOGGLE) c = (state == TEST) ? CMD_STOP : CMD_START;
      if (c == CMD_START && state == VEILLE) {
        if (v < V_START)          announceState(state, "refus_tension_basse");
        else if (isnan(temp))     announceState(state, "refus_capteur_temperature");
        else if (temp > T_MAX)    announceState(state, "refus_temperature_haute");
        else {
          qMah = 0; vStart = v; vFirst = v; iSumWin = 0; tMaxWin = temp; nWin = 0;
          windowSent = false; testStartUs = f.t_us; prevUs = f.t_us;
          nLowV = nHighI = nHighT = nSensor = 0;
          setState(TEST, "commande");
        }
      } else if (c == CMD_STOP && state == TEST) {
        setState(VEILLE, "arret_manuel");
      } else if (c == CMD_RESET) {
        qMah = 0;
        setState(VEILLE, "remise_a_zero");
      }
    }

    // 3) Securite et comptage de Coulomb pendant le test
    if (state == TEST) {
      float dt = (f.t_us - prevUs) / 1e6f;     // duree reelle ecoulee
      prevUs = f.t_us;
      qMah += (double)i * dt * 1000.0 / 3600.0; // Q(k) = Q(k-1) + I.dt/3600

      nHighI  = (i > I_MAX) ? nHighI + 1 : 0;
      nHighT  = (!isnan(temp) && temp > T_MAX) ? nHighT + 1 : 0;
      nSensor = isnan(temp) ? nSensor + 1 : 0;
      nLowV   = (v < V_CUT) ? nLowV + 1 : 0;

      if      (nHighI  >= CONFIRM) setState(DEFAUT, "surintensite");
      else if (nHighT  >= CONFIRM) setState(DEFAUT, "surchauffe");
      else if (nSensor >= 20)      setState(DEFAUT, "capteur_temperature");
      else if (nLowV   >= CONFIRM) {
        setState(TERMINE, "tension_de_coupure");
        char b[200];
        snprintf(b, sizeof(b),
                 "{\"q_mah\":%.2f,\"soh_pct\":%.2f,\"valide\":%s,\"duree_s\":%lu,\"methode\":\"coulomb\",\"ts\":%ld}",
                 qMah, 100.0 * qMah / Q_NOM_MAH, vStart >= V_FULL ? "true" : "false",
                 (unsigned long)((f.t_us - testStartUs) / 1000000), (long)nowEpoch());
        sendEvent(EV_SOH, b);
      }
    }

    // 4) Echantillon a 1 Hz : moyenne de 10 valeurs filtrees + normalisation
    sumV += v; sumI += i;
    if (++tick >= TICKS_PER_SAMPLE) {
      Sample s;
      s.seq = ++seq;
      s.ts = nowEpoch();
      s.t_ms = millis();
      s.v = sumV / tick;
      s.i = sumI / tick;
      s.temp = temp;
      s.q_mah = (float)qMah;
      s.v_n = clamp01((s.v - V_CUT) / (4.2f - V_CUT));
      s.i_n = clamp01(s.i / I_MAX);
      s.t_n = isnan(temp) ? 0 : clamp01(temp / T_MAX);
      s.state = state;
      tick = 0; sumV = 0; sumI = 0;

      // Caracteristiques de la fenetre initiale (entrees du futur modele, jalon 3)
      if (state == TEST && !windowSent) {
        nWin++; iSumWin += s.i;
        if (!isnan(temp) && temp > tMaxWin) tMaxWin = temp;
        if (nWin == 1) vFirst = s.v;
        if (nWin >= WINDOW_S) {
          char b[200];
          snprintf(b, sizeof(b),
                   "{\"n\":%lu,\"v_debut\":%.3f,\"v_fin\":%.3f,\"pente_mv_min\":%.2f,\"i_moy\":%.3f,\"t_max\":%.1f}",
                   (unsigned long)nWin, vFirst, s.v,
                   (s.v - vFirst) * 1000.0f / (WINDOW_S / 60.0f), iSumWin / nWin, tMaxWin);
          sendEvent(EV_FENETRE, b);
          windowSent = true;
        }
      }

      if (xQueueSend(qSample, &s, 0) != pdTRUE) lostSample++;
      if (xSemaphoreTake(mtxView, pdMS_TO_TICKS(5)) == pdTRUE) {
        view = s;
        xSemaphoreGive(mtxView);
      }
    }
    uint32_t d = (uint32_t)(esp_timer_get_time() - t0);
    if (d > maxProcUs) maxProcUs = d;
    traceAdd(1, t0);
  }
}

// ---------- Tache 3 : communication (JSON ; publication MQTT au jalon 3) ----------
void printMetrics() {
  Serial.printf("# metriques : pertes qRaw=%lu qSample=%lu ticks_manques=%lu\n",
                (unsigned long)lostRaw, (unsigned long)lostSample, (unsigned long)missedTicks);
  Serial.printf("# durees max (us) : acq=%lu trait=%lu com=%lu affich=%lu ; gigue max=%lu\n",
                (unsigned long)maxAcqUs, (unsigned long)maxProcUs, (unsigned long)maxComUs,
                (unsigned long)maxDispUs, (unsigned long)maxJitterUs);
  Serial.printf("# pile libre min (octets) : acq=%u trait=%u com=%u affich=%u ; tas libre=%u\n",
                (unsigned)uxTaskGetStackHighWaterMark(hAcq), (unsigned)uxTaskGetStackHighWaterMark(hProc),
                (unsigned)uxTaskGetStackHighWaterMark(hCom), (unsigned)uxTaskGetStackHighWaterMark(hDisp),
                (unsigned)ESP.getFreeHeap());
  Serial.printf("# wifi=%s heure=%s\n", WiFi.status() == WL_CONNECTED ? "connecte" : "deconnecte",
                nowEpoch() ? "synchronisee" : "indisponible");
}

void taskCommunication(void *) {
  Sample s;
  Event e;
  char buf[260], temp[12];
  for (;;) {
    while (Serial.available()) {
      char k = Serial.read();
      Cmd c;
      if (k == 's')      { c = CMD_START; xQueueSend(qCmd, &c, 0); }
      else if (k == 'x') { c = CMD_STOP;  xQueueSend(qCmd, &c, 0); }
      else if (k == 'r') { c = CMD_RESET; xQueueSend(qCmd, &c, 0); }
      else if (k == 'm') printMetrics();
      else if (k == 't') { traceN = 0; traceT0 = esp_timer_get_time(); }
    }
    if (traceT0 && esp_timer_get_time() - traceT0 > TRACE_US + 200000) {
      traceT0 = 0;
      Serial.println("# trace tache;debut_us;duree_us");
      for (int k = 0; k < traceN; k++)
        Serial.printf("# trace %s;%lu;%lu\n", TASK_NAME[traceBuf[k].task],
                      (unsigned long)traceBuf[k].start_us, (unsigned long)traceBuf[k].dur_us);
    }
    while (xQueueReceive(qEvent, &e, 0) == pdTRUE)
      Serial.printf("%s %s\n", EV_TOPIC[e.type], e.json);

    if (xQueueReceive(qSample, &s, pdMS_TO_TICKS(50)) == pdTRUE) {
      int64_t t0 = esp_timer_get_time();
      if (isnan(s.temp)) strcpy(temp, "null");
      else snprintf(temp, sizeof(temp), "%.1f", s.temp);
      snprintf(buf, sizeof(buf),
        "{\"seq\":%lu,\"ts\":%ld,\"t_ms\":%lu,\"v\":%.3f,\"i_ma\":%.1f,\"t_c\":%s,"
        "\"q_mah\":%.3f,\"norm\":[%.3f,%.3f,%.3f],\"etat\":\"%s\"}",
        (unsigned long)s.seq, (long)s.ts, (unsigned long)s.t_ms, s.v, s.i * 1000.0f, temp,
        s.q_mah, s.v_n, s.i_n, s.t_n, STATE_NAME[s.state]);
      Serial.printf("%stelemetrie %s\n", TOPIC_BASE, buf);
      uint32_t d = (uint32_t)(esp_timer_get_time() - t0);
      if (d > maxComUs) maxComUs = d;
      traceAdd(2, t0);
    }
  }
}

// ---------- Tache 4 : affichage OLED ----------
void taskDisplay(void *) {
  TickType_t last = xTaskGetTickCount();
  Sample s = {};
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
    if (!oledOk) continue;
    if (xSemaphoreTake(mtxView, pdMS_TO_TICKS(20)) == pdTRUE) {
      s = view;
      xSemaphoreGive(mtxView);
    }
    int64_t t0 = esp_timer_get_time();
    oled.clearDisplay();
    oled.setCursor(0, 0);
    oled.printf("Etat : %s\n\n", STATE_NAME[s.state]);
    oled.printf("U : %.3f V\n", s.v);
    oled.printf("I : %.0f mA\n", s.i * 1000.0f);
    if (isnan(s.temp)) oled.print("T : --\n"); else oled.printf("T : %.1f C\n", s.temp);
    oled.printf("Q : %.2f mAh\n", s.q_mah);
    xSemaphoreTake(mtxI2C, portMAX_DELAY);
    oled.display();
    xSemaphoreGive(mtxI2C);
    uint32_t d = (uint32_t)(esp_timer_get_time() - t0);
    if (d > maxDispUs) maxDispUs = d;
    traceAdd(3, t0);
  }
}

// ---------- Initialisation ----------
void setup() {
  pinMode(PIN_LOAD, OUTPUT);
  digitalWrite(PIN_LOAD, LOW);              // etat sur : charge coupee au demarrage
  Serial.begin(115200);
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);

  oledOk = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  if (oledOk) { oled.setTextColor(SSD1306_WHITE); oled.clearDisplay(); oled.display(); }
  else Serial.println("# erreur : OLED absent");

  if (!ads.begin(0x48)) {
    Serial.println("# erreur : ADS1115 absent, arret en etat sur");
    for (;;) delay(1000);
  }
  ads.setDataRate(RATE_ADS1115_250SPS);

  ds.begin();
  ds.setWaitForConversion(false);

#if USE_NTP
  WiFi.begin("Wokwi-GUEST", "", 6);         // non bloquant
  configTime(0, 0, "pool.ntp.org");
#endif

  qRaw    = xQueueCreate(10, sizeof(RawFrame));
  qSample = xQueueCreate(10, sizeof(Sample));
  qCmd    = xQueueCreate(8, sizeof(Cmd));
  qEvent  = xQueueCreate(6, sizeof(Event));
  mtxI2C  = xSemaphoreCreateMutex();
  mtxView = xSemaphoreCreateMutex();

  //                      nom       pile  param prio handle coeur
  xTaskCreatePinnedToCore(taskProcessing,    "trait",  4096, NULL, 3, &hProc, 1);
  xTaskCreatePinnedToCore(taskCommunication, "com",    4096, NULL, 2, &hCom,  0);
  xTaskCreatePinnedToCore(taskDisplay,       "affich", 4096, NULL, 1, &hDisp, 0);
  xTaskCreatePinnedToCore(taskAcquisition,   "acq",    4096, NULL, 4, &hAcq,  1);

  const esp_timer_create_args_t args = { .callback = &onTick, .arg = nullptr,
                                         .dispatch_method = ESP_TIMER_TASK, .name = "tick" };
  esp_timer_create(&args, &tickTimer);
  esp_timer_start_periodic(tickTimer, TICK_MS * 1000);

  pinMode(PIN_BTN_RUN, INPUT_PULLUP);
  pinMode(PIN_BTN_RST, INPUT_PULLUP);
  for (intptr_t k = 0; k < 2; k++) {
    tmrBtn[k] = xTimerCreate("btn", pdMS_TO_TICKS(30), pdFALSE, (void *)k, onButtonStable);
    attachInterruptArg(digitalPinToInterrupt(BTN_PIN[k]), isrButton, (void *)k, CHANGE);
  }

  Serial.println("# equipe09 - noeud Edge pret (s=demarrer x=arreter r=raz m=metriques t=trace)");
}

void loop() { vTaskDelay(portMAX_DELAY); }
