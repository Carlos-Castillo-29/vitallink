/*
  VitalLink – Diagnóstico del sensor MAX30102 en la pulsera (XIAO ESP32-S3)
  Placa: XIAO_ESP32S3 · USB CDC On Boot: Enabled.
  Envía los resultados por el Monitor Serie (115200) y por MQTT al tópico
  vitallink/vitallink-dupla01/diag (cada 15 s). Después, vuelve a cargar VitalLink_Pulsera_XIAO_v9.

  Qué revisa:
    1. Qué pines tienen pull-up (los pone el módulo del sensor en SDA y SCL cuando está alimentado).
    2. Busca el sensor (I2C 0x57) en TODAS las combinaciones de pines libres
       D0, D3, D4, D5, D6, D7, D8, D9, D10 (no toca D1 = SOS ni D2 = motor).
    3. Si lo encuentra: lee el PartID (MAX30102 = 0x15), enciende el LED rojo e IR 3 s y lee el valor IR.
*/
#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>

#include "secretos.h"   // WIFI_SSID y WIFI_PASS (no se sube a GitHub: copiar secretos.ejemplo.h como secretos.h)
const char* TOPICO    = "vitallink/vitallink-dupla01/diag";

struct Pin { const char* nombre; int gpio; };
const Pin PINES[] = { {"D0", 1}, {"D3", 4}, {"D4", 5}, {"D5", 6}, {"D6", 43}, {"D7", 44}, {"D8", 7}, {"D9", 8}, {"D10", 9} };
const int NP = sizeof(PINES) / sizeof(PINES[0]);

WiFiClient net;
PubSubClient mqtt(net);

void informar(const String& s) {
  Serial.println(s);
  if (mqtt.connected()) { mqtt.publish(TOPICO, s.c_str()); mqtt.loop(); delay(30); }
}

bool responde(uint8_t dir) { Wire.beginTransmission(dir); return Wire.endTransmission() == 0; }

uint8_t leerReg(uint8_t reg) {
  Wire.beginTransmission(0x57); Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0xFF;
  if (Wire.requestFrom(0x57, 1) != 1) return 0xFF;
  return Wire.read();
}
void escribirReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(0x57); Wire.write(reg); Wire.write(val); Wire.endTransmission();
}

void diagnostico() {
  informar("===== DIAGNOSTICO MAX30102 =====");
  Wire.end();
  // 1) Pull-ups: con el pull-down interno activo, un pin que lee 1 tiene un pull-up externo (el del módulo)
  String pu = "1) Pines con pull-up externo:";
  int nPu = 0;
  for (int i = 0; i < NP; i++) {
    pinMode(PINES[i].gpio, INPUT_PULLDOWN); delay(3);
    if (digitalRead(PINES[i].gpio)) { pu += " "; pu += PINES[i].nombre; nPu++; }
    pinMode(PINES[i].gpio, INPUT);
  }
  if (!nPu) pu += " NINGUNO (el modulo no recibe 3V3/GND o SDA/SCL no llegan a ningun pin)";
  informar(pu);
  // 1b) Con el pull-up interno activo, un pin que lee 0 está en corto a GND (o unido a algo que lo baja)
  String gnd = "1b) Pines unidos a GND (corto):";
  int nG = 0;
  for (int i = 0; i < NP; i++) {
    pinMode(PINES[i].gpio, INPUT_PULLUP); delay(3);
    if (!digitalRead(PINES[i].gpio)) { gnd += " "; gnd += PINES[i].nombre; nG++; }
    pinMode(PINES[i].gpio, INPUT);
  }
  if (!nG) gnd += " ninguno";
  informar(gnd);
  // 1c) ¿D8 está unido eléctricamente a otro pin? (pone D8 en 1 y en 0 y mira quién lo sigue)
  String uni = "1c) Pines unidos a D8:";
  int nU = 0;
  for (int i = 0; i < NP; i++) {
    if (PINES[i].gpio == 7) continue;
    pinMode(PINES[i].gpio, INPUT);
    pinMode(7, OUTPUT); digitalWrite(7, HIGH); delay(2); int a = digitalRead(PINES[i].gpio);
    digitalWrite(7, LOW); delay(2); int b = digitalRead(PINES[i].gpio);
    if (a == 1 && b == 0) { uni += " "; uni += PINES[i].nombre; nU++; }
  }
  pinMode(7, INPUT);
  if (!nU) uni += " ninguno";
  informar(uni);

  // 2) Busca 0x57 en todas las combinaciones SDA/SCL
  int sdaOk = -1, sclOk = -1;
  for (int a = 0; a < NP && sdaOk < 0; a++)
    for (int b = 0; b < NP; b++) {
      if (a == b) continue;
      Wire.end(); Wire.begin(PINES[a].gpio, PINES[b].gpio, 100000);
      if (responde(0x57)) { sdaOk = a; sclOk = b; break; }
    }
  if (sdaOk < 0) {
    informar("2) El sensor (0x57) NO responde en ninguna combinacion de pines.");
    informar("   Revisa VIN->3V3, GND->GND y el puente 1V8/3V3 del modulo. Si esta todo bien, el sensor esta danado.");
    Wire.end();
    return;
  }
  String donde = String("2) Sensor encontrado: SDA=") + PINES[sdaOk].nombre + "  SCL=" + PINES[sclOk].nombre;
  if (PINES[sdaOk].gpio == 5 && PINES[sclOk].gpio == 6) donde += "  (conexion CORRECTA)";
  else donde += "  -> el programa espera SDA=D4 y SCL=D5: mueve los cables o cambia PIN_SDA/PIN_SCL";
  informar(donde);

  // 3) Identificación y prueba del LED
  uint8_t id = leerReg(0xFF);
  informar(String("3) PartID=0x") + String(id, HEX) + (id == 0x15 ? " (MAX30102 OK)" : " (no es 0x15: modulo raro o danado)"));
  escribirReg(0x09, 0x40); delay(100);            // reset
  escribirReg(0x08, 0x10);                        // FIFO con rollover
  escribirReg(0x09, 0x03);                        // modo SpO2 (rojo + IR)
  escribirReg(0x0A, 0x27);                        // 100 muestras/s, 411 us
  escribirReg(0x0C, 0x3F); escribirReg(0x0D, 0x3F);   // ~12 mA
  informar("   LED rojo e IR encendidos 3 s: mira el sensor, debe verse rojo.");
  delay(3000);
  // Lee la última muestra (6 bytes: rojo, IR)
  Wire.beginTransmission(0x57); Wire.write(0x07); Wire.endTransmission(false);
  Wire.requestFrom(0x57, 6);
  long red = 0, ir = 0;
  for (int i = 0; i < 3; i++) red = (red << 8) | Wire.read();
  for (int i = 0; i < 3; i++) ir = (ir << 8) | Wire.read();
  red &= 0x3FFFF; ir &= 0x3FFFF;
  informar(String("   Lectura: rojo=") + red + "  IR=" + ir + "  (sin dedo ~ <5000, con dedo encima sube mucho)");
  escribirReg(0x09, 0x80);                        // apagado
  informar("   -> SENSOR OK");
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) delay(250);
  mqtt.setServer("broker.hivemq.com", 1883);
  mqtt.setBufferSize(512);
  if (WiFi.status() == WL_CONNECTED) mqtt.connect((String("vitallink-diag-") + String((uint32_t)esp_random(), HEX)).c_str());
}

void loop() {
  if (WiFi.status() == WL_CONNECTED && !mqtt.connected())
    mqtt.connect((String("vitallink-diag-") + String((uint32_t)esp_random(), HEX)).c_str());
  diagnostico();
  uint32_t t = millis();
  while (millis() - t < 15000) { mqtt.loop(); delay(50); }
}
