// Puce personnalisee Wokwi : modele simplifie de l'ADS1115 (CAN 16 bits, I2C 0x48).
// Wokwi ne propose pas ce composant : ce modele repond aux registres utilises par
// la bibliotheque Adafruit_ADS1X15 (conversion simple, entrees A0..A3, gain).
// Limites : conversion instantanee, sans bruit, sans mode differentiel ni comparateur.
#include "wokwi-api.h"
#include <stdint.h>
#include <stdlib.h>

typedef struct {
  pin_t ain[4];
  uint16_t reg[4];      // 0 conversion, 1 configuration, 2 et 3 seuils
  uint8_t pointer;
  uint8_t byte_index;
  uint16_t shift;
} chip_t;

static const float FULL_SCALE[8] = {6.144f, 4.096f, 2.048f, 1.024f, 0.512f, 0.256f, 0.256f, 0.256f};

static void convert(chip_t *c) {
  int mux = (c->reg[1] >> 12) & 7;
  float fs = FULL_SCALE[(c->reg[1] >> 9) & 7];
  /* Observe dans Wokwi : pin_adc_read() rapporte un potentiometre sur une echelle 0..5 V.
     Les potentiometres representant des signaux alimentes en 3,3 V, on remet a l'echelle. */
  float volts = (mux >= 4) ? pin_adc_read(c->ain[mux - 4]) * (3.3f / 5.0f) : 0.0f;
  float code = volts / fs * 32768.0f;
  if (code > 32767) code = 32767;
  if (code < -32768) code = -32768;
  c->reg[0] = (uint16_t)(int16_t)code;
  c->reg[1] |= 0x8000;  // bit OS : conversion terminee
}

static bool on_connect(void *data, uint32_t address, bool read) {
  chip_t *c = (chip_t *)data;
  c->byte_index = 0;
  return true;
}

static uint8_t on_read(void *data) {
  chip_t *c = (chip_t *)data;
  uint16_t v = c->reg[c->pointer];
  uint8_t out = (c->byte_index & 1) ? (v & 0xFF) : (v >> 8);
  c->byte_index++;
  return out;
}

static bool on_write(void *data, uint8_t value) {
  chip_t *c = (chip_t *)data;
  if (c->byte_index == 0) {
    c->pointer = value & 3;
  } else if (c->byte_index == 1) {
    c->shift = (uint16_t)value << 8;
  } else if (c->byte_index == 2) {
    c->reg[c->pointer] = c->shift | value;
    if (c->pointer == 1) convert(c);
  }
  c->byte_index++;
  return true;
}

static void on_disconnect(void *data) {}

void chip_init(void) {
  chip_t *c = calloc(1, sizeof(chip_t));
  c->ain[0] = pin_init("A0", ANALOG);
  c->ain[1] = pin_init("A1", ANALOG);
  c->ain[2] = pin_init("A2", ANALOG);
  c->ain[3] = pin_init("A3", ANALOG);
  c->reg[1] = 0x8583;   // valeur de reinitialisation du registre de configuration
  const i2c_config_t cfg = {
    .address = 0x48,
    .scl = pin_init("SCL", INPUT_PULLUP),
    .sda = pin_init("SDA", INPUT_PULLUP),
    .connect = on_connect,
    .read = on_read,
    .write = on_write,
    .disconnect = on_disconnect,
    .user_data = c,
  };
  i2c_init(&cfg);
}
