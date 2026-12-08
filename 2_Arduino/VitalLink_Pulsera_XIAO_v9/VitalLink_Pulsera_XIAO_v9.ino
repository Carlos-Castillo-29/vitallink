/*
  VitalLink – NODO 1: PULSERA v9.0 (hardware real: Seeed Studio XIAO ESP32-S3)
  -----------------------------------------------------------------------------
  Placa en Arduino IDE: "XIAO_ESP32S3"  |  Tools -> USB CDC On Boot: "Enabled"
  Librerías: "SparkFun MAX3010x Pulse and Proximity Sensor Library" y "PubSubClient".

  Hardware:
    - Seeed Studio XIAO ESP32-S3
    - Sensor MAX30102 (I2C, dirección 0x57)
    - Motor de vibración plano 3 V + BC547 + 1N4148 (en paralelo al motor) + R 1 kΩ
    - Pulsador 12x12 mm (SOS)
    - La pantalla OLED está en la base.

  Alimentación (etapa de pruebas, sin batería):
    Fuente 5 V única -> diodo 1N5819 (ánodo a la fuente) -> pin "VUSB" del XIAO (arriba a la
    izquierda, mirando la placa por detrás) ; GND de la fuente -> GND del XIAO.
    No conectes el USB-C y la fuente al mismo tiempo sin el diodo.
  Con batería (más adelante): LiPo 3,7 V a los pads BAT+ / BAT- de la parte trasera,
    interruptor de enganche en serie con BAT+, divisor 100k/100k de BAT+ a D0 y
    CON_BATERIA = 1 en este código.

  Pines (XIAO -> GPIO):
    D0 = GPIO1  medición de batería (divisor 100k/100k desde BAT+)  [solo con batería]
    D1 = GPIO2  pulsador SOS -> GND               (INPUT_PULLUP)
    D2 = GPIO3  R 1 kΩ -> base del BC547 -> motor de vibración
    D3 = GPIO4  libre (ya no se usa interruptor de contacto)
    D4 = GPIO5  libre (antes SDA; se movió a D8)
    D5 = GPIO6  SCL del MAX30102
    D8 = GPIO7  SDA del MAX30102
    3V3         VIN del MAX30102 y (+) del motor
    LED naranjo de la placa (GPIO21): parpadea mientras conecta, fijo apagado = conectado.

  Comunicación: WiFi + MQTT (broker.hivemq.com). Debe usar la misma red y el mismo
  DEVICE_ID que la base.
  Tramas:
    Pulsera -> Base : $HR,seq,bpm,spo2,bat,flags*CS   $SOS,seq,bpm*CS
                      $ACK,seqCmd*CS                  $PONG,seqCmd,t*CS
    Base -> Pulsera : $VIB,seq,patron*CS   $CFG,seq,hrMin,hrMax,tConf*CS
                      $PING,seq,t*CS        $ACK,seqSOS*CS
  Cambios v9.0 (seguridad, ISO 27400):
    - MQTT cifrado con TLS: broker.hivemq.com:8883 (antes 1883 sin cifrar), con WiFiClientSecure.
    - Se valida el certificado del servidor con las raíces Amazon Root CA 1 y Starfield Services G2
      (no se usa setInsecure). Si el certificado no es válido, la pulsera no se conecta.
    - El saludo TLS tiene un límite de 10 s; mientras reconecta, el SOS y la vibración siguen funcionando.
  Cambios v8.1:
    - Diagnóstico del sensor: muestra el PartID al iniciar, reintenta cada 5 s si no responde y
      lo reinicia solo si deja de entregar muestras (por ejemplo, por ruido del motor o un cable flojo).
  Cambios v8 (vibración):
    - Cada evento tiene su propio patrón y se repite (ver tabla VIBRACIONES más abajo).
    - Vibra al conectarse con la base y al perder la conexión (la base envía $PING cada 2 s).
    - La reconexión WiFi/MQTT ya no bloquea: el botón SOS y la vibración siguen funcionando.
    - Pulsos de 300 ms como mínimo (el motor 1027 tarda ~100 ms en tomar velocidad).
  Cambios v7:
    - Lee TODAS las muestras del sensor (FIFO a 100 Hz). Antes solo leía la última y, como el
      WiFi/MQTT ocupa tiempo, se perdían muestras y latidos -> el pulso tardaba en actualizarse.
    - Tiempo de cada latido medido por muestras (10 ms exactos), no por millis().
    - Promedio de 4 latidos con descarte de latidos falsos (±30 % del promedio).
    - Envía la trama $HR en cada latido (bit 4 de flags = "latido") y como mínimo 1 vez por segundo.
      La base usa ese bit para animar el corazón en la pantalla.
    - Ganancia automática del LED: sube la intensidad si la señal es débil (muñeca) y la baja si
      satura (dedo). La detección de contacto usa siempre el valor IR normalizado.
    - SpO2 calculado con la componente pulsátil (AC/DC) de rojo e IR, suavizado. Sigue siendo referencial.
  Uso: poner el dedo/piel sobre el MAX30102 (contacto firme). Mantener SOS 1 s envía la alerta.
  Detección de "pulsera puesta": la hace el propio MAX30102 midiendo la luz infrarroja
  reflejada (IR). Con piel encima la lectura IR sube mucho; sin piel queda baja.
  Para calibrar, deja DEBUG_IR en 1 y mira en el Monitor Serie el valor "IR" con y sin
  la pulsera puesta; ajusta IR_PUESTA e IR_SACADA si hace falta.
*/
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <spo2_algorithm.h> // asegura que se use la librería SparkFun MAX3010x
#include <MAX30105.h>       // SparkFun MAX3010x (sirve para MAX30102)
#include <heartRate.h>

// ---------------- Configuración ----------------
#include "secretos.h"   // WIFI_SSID y WIFI_PASS, misma red que la base (2,4 GHz). No se sube a GitHub:
                        // copiar secretos.ejemplo.h como secretos.h y completar.
const char* MQTT_HOST   = "broker.hivemq.com";
const uint16_t MQTT_PORT = 8883;                           // MQTT sobre TLS (cifrado)
#define DEVICE_ID "vitallink-dupla01"                       // mismo valor en la base

// Raíces de confianza del certificado de broker.hivemq.com (cadena: mqttdashboard.com -> Amazon RSA 2048 M04
// -> Amazon Root CA 1, que también está firmada por Starfield Services G2). Vencen en 2038 y 2037.
// SHA-256: Amazon Root CA 1 = 8ECDE688...AE98196E | Starfield Services G2 = 568D6905...E63EDAB5
const char* RAIZ_CA = R"PEM(
-----BEGIN CERTIFICATE-----
MIIDQTCCAimgAwIBAgITBmyfz5m/jAo54vB4ikPmljZbyjANBgkqhkiG9w0BAQsF
ADA5MQswCQYDVQQGEwJVUzEPMA0GA1UEChMGQW1hem9uMRkwFwYDVQQDExBBbWF6
b24gUm9vdCBDQSAxMB4XDTE1MDUyNjAwMDAwMFoXDTM4MDExNzAwMDAwMFowOTEL
MAkGA1UEBhMCVVMxDzANBgNVBAoTBkFtYXpvbjEZMBcGA1UEAxMQQW1hem9uIFJv
b3QgQ0EgMTCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBALJ4gHHKeNXj
ca9HgFB0fW7Y14h29Jlo91ghYPl0hAEvrAIthtOgQ3pOsqTQNroBvo3bSMgHFzZM
9O6II8c+6zf1tRn4SWiw3te5djgdYZ6k/oI2peVKVuRF4fn9tBb6dNqcmzU5L/qw
IFAGbHrQgLKm+a/sRxmPUDgH3KKHOVj4utWp+UhnMJbulHheb4mjUcAwhmahRWa6
VOujw5H5SNz/0egwLX0tdHA114gk957EWW67c4cX8jJGKLhD+rcdqsq08p8kDi1L
93FcXmn/6pUCyziKrlA4b9v7LWIbxcceVOF34GfID5yHI9Y/QCB/IIDEgEw+OyQm
jgSubJrIqg0CAwEAAaNCMEAwDwYDVR0TAQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMC
AYYwHQYDVR0OBBYEFIQYzIU07LwMlJQuCFmcx7IQTgoIMA0GCSqGSIb3DQEBCwUA
A4IBAQCY8jdaQZChGsV2USggNiMOruYou6r4lK5IpDB/G/wkjUu0yKGX9rbxenDI
U5PMCCjjmCXPI6T53iHTfIUJrU6adTrCC2qJeHZERxhlbI1Bjjt/msv0tadQ1wUs
N+gDS63pYaACbvXy8MWy7Vu33PqUXHeeE6V/Uq2V8viTO96LXFvKWlJbYK8U90vv
o/ufQJVtMVT8QtPHRh8jrdkPSHCa2XV4cdFyQzR1bldZwgJcJmApzyMZFo6IQ6XU
5MsI+yMRQ+hDKXJioaldXgjUkK642M4UwtBV8ob2xJNDd2ZhwLnoQdeXeGADbkpy
rqXRfboQnoZsG4q5WTP468SQvvG5
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIID7zCCAtegAwIBAgIBADANBgkqhkiG9w0BAQsFADCBmDELMAkGA1UEBhMCVVMx
EDAOBgNVBAgTB0FyaXpvbmExEzARBgNVBAcTClNjb3R0c2RhbGUxJTAjBgNVBAoT
HFN0YXJmaWVsZCBUZWNobm9sb2dpZXMsIEluYy4xOzA5BgNVBAMTMlN0YXJmaWVs
ZCBTZXJ2aWNlcyBSb290IENlcnRpZmljYXRlIEF1dGhvcml0eSAtIEcyMB4XDTA5
MDkwMTAwMDAwMFoXDTM3MTIzMTIzNTk1OVowgZgxCzAJBgNVBAYTAlVTMRAwDgYD
VQQIEwdBcml6b25hMRMwEQYDVQQHEwpTY290dHNkYWxlMSUwIwYDVQQKExxTdGFy
ZmllbGQgVGVjaG5vbG9naWVzLCBJbmMuMTswOQYDVQQDEzJTdGFyZmllbGQgU2Vy
dmljZXMgUm9vdCBDZXJ0aWZpY2F0ZSBBdXRob3JpdHkgLSBHMjCCASIwDQYJKoZI
hvcNAQEBBQADggEPADCCAQoCggEBANUMOsQq+U7i9b4Zl1+OiFOxHz/Lz58gE20p
OsgPfTz3a3Y4Y9k2YKibXlwAgLIvWX/2h/klQ4bnaRtSmpDhcePYLQ1Ob/bISdm2
8xpWriu2dBTrz/sm4xq6HZYuajtYlIlHVv8loJNwU4PahHQUw2eeBGg6345AWh1K
Ts9DkTvnVtYAcMtS7nt9rjrnvDH5RfbCYM8TWQIrgMw0R9+53pBlbQLPLJGmpufe
hRhJfGZOozptqbXuNC66DQO4M99H67FrjSXZm86B0UVGMpZwh94CDklDhbZsc7tk
6mFBrMnUVN+HL8cisibMn1lUaJ/8viovxFUcdUBgF4UCVTmLfwUCAwEAAaNCMEAw
DwYDVR0TAQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMCAQYwHQYDVR0OBBYEFJxfAN+q
AdcwKziIorhtSpzyEZGDMA0GCSqGSIb3DQEBCwUAA4IBAQBLNqaEd2ndOxmfZyMI
bw5hyf2E3F/YNoHN2BtBLZ9g3ccaaNnRbobhiCPPE95Dz+I0swSdHynVv/heyNXB
ve6SbzJ08pGCL72CQnqtKrcgfU28elUSwhXqvfdqlS5sdJ/PHLTyxQGjhdByPq1z
qwubdQxtRbeOlKyWN7Wg0I8VRw7j6IPdj/3vQQF3zCepYoUz8jcI73HPdwbeyBkd
iEDPfUYd/x7H4c7/I9vG+o1VTqkC50cRRj70/b17KSa7qWFiNyi2LSr2EIZkyXCn
0q23KXB56jzaYyWf/Wi3MOxw+3WKt21gZ7IeyLnp2KhvAotnDU0mV3HaIPzBSlCN
sSi6
-----END CERTIFICATE-----
)PEM";
const char* TOPIC_TX = "vitallink/" DEVICE_ID "/pulsera";  // pulsera -> base
const char* TOPIC_RX = "vitallink/" DEVICE_ID "/base";     // base -> pulsera

// Detección de contacto con la piel (valores IR del MAX30102, con histéresis)
// (valores medidos con el LED en LED_REF; con ganancia automática se normalizan a esa intensidad)
const long IR_PUESTA = 50000;    // sobre este valor durante 0,5 s -> pulsera puesta
const long IR_SACADA = 30000;    // bajo este valor durante 1 s   -> pulsera sacada
const uint8_t LED_REF = 0x1F;    // intensidad de referencia (~6 mA) para detectar contacto
const uint8_t LED_MAX = 0xC0;    // intensidad máxima permitida (~38 mA) en la muñeca
const long IR_OBJ_MIN = 80000;   // si la señal IR (con contacto) es menor, sube el LED
const long IR_OBJ_MAX = 200000;  // si es mayor, baja el LED (el ADC satura en 262143)
#define DEBUG_IR 1               // 1 = muestra el valor IR cada 2 s en el Monitor Serie

#define CON_BATERIA 0   // 0 = alimentada por la fuente 5 V (sin divisor). 1 = con LiPo y divisor en D0.

// ---------------- Pines (XIAO ESP32-S3) ----------------
const int PIN_BAT  = 1;   // D0
const int PIN_SOS  = 2;   // D1
const int PIN_VIB  = 3;   // D2 -> 1 kΩ -> BC547
const int PIN_SDA  = 7;   // D8 (antes D4/GPIO5: el pad D4 no hacía contacto con el sensor)
const int PIN_SCL  = 6;   // D5
const int PIN_LED  = 21;  // LED de usuario de la XIAO (se enciende con LOW)

WiFiClientSecure net;   // TLS: cifra todo el tráfico MQTT y valida el certificado del broker
PubSubClient mqtt(net);
MAX30105 sensor;
bool sensorOK = false;

// Pulso: promedio de los últimos latidos
const uint8_t N_LAT = 4;
uint8_t  latidos[N_LAT]; uint8_t latIdx = 0, latCnt = 0;
uint32_t nMuestra = 0;              // contador de muestras (100 Hz -> 10 ms c/u)
uint32_t muestraUltLatido = 0;
uint8_t  spo2 = 0;
float    spo2f = 0;
uint8_t  ledAmp = LED_REF;
uint32_t ignorarHasta = 0;          // tras cambiar la ganancia, ignora latidos falsos
bool     latidoNuevo = false;       // se envía como bit 4 en flags
long     redMin = 0x7FFFFFFF, redMax = 0, irMin = 0x7FFFFFFF, irMax = 0;

// ---------------- Estado ----------------
uint32_t seqTx = 0;
int32_t  lastRxSeq = -1;
uint8_t  hrMin = 50, hrMax = 120, tConf = 10;
float    battery = 100.0;
uint16_t bpm = 0;
bool     contacto = false;
uint32_t ultimoRxBase = 0;          // último mensaje recibido desde la base

// SOS
bool     sosActivo = false;
uint32_t sosSeq = 0, sosInicio = 0, sosUltimoEnvio = 0;
uint32_t sosPresionDesde = 0;
bool     sosYaDisparado = false;

// ---------------- VIBRACIONES ----------------
// Cada patrón = lista de tiempos ON, OFF, ON, OFF... (ms), cuántas veces se repite y pausa entre repeticiones.
//   ·  = pulso corto (300 ms)     ━ = pulso largo (700 ms)
//   Evento                          Ritmo           Repite   Lo pide
//   V_LISTO       encendida          ·               1        la pulsera (WiFi + MQTT OK)
//   V_CONECTADA   enlace con base    · ·             2        la pulsera (llegó el 1er PING de la base)
//   V_PERDIDA     sin enlace         ━ ━             3        la pulsera (7 s sin mensajes de la base)
//   V_SOS_ENVIADO SOS activado       · · ·           2        botón SOS (1 s)
//   V_SOS_OK      base recibió SOS   ━ ·             3        $ACK de la base
//   V_SOS_FALLA   SOS sin respuesta  · · · · · ·     2        30 s sin $ACK
//   V_AYUDA       ayuda en camino    ━ ━ ━           3        base: botón ACK  ($VIB,..,2)
//   V_PRUEBA      prueba / TEST      · ━ ·           2        base: botón TEST ($VIB,..,3)
//   V_ALARMA      pulso fuera rango  · · · ━         3        base: ALARMA     ($VIB,..,4) — se repite cada 15 s
struct Patron { const uint16_t* t; uint8_t n; uint8_t reps; uint16_t pausa; uint8_t prioridad; };
const uint16_t T_LISTO[]    = {300};
const uint16_t T_CONECTA[]  = {300, 150, 300};
const uint16_t T_PERDIDA[]  = {700, 300, 700};
const uint16_t T_SOS_ENV[]  = {300, 150, 300, 150, 300};
const uint16_t T_SOS_OK[]   = {700, 200, 300};
const uint16_t T_SOS_FALLA[]= {300, 120, 300, 120, 300, 120, 300, 120, 300, 120, 300};
const uint16_t T_AYUDA[]    = {700, 300, 700, 300, 700};
const uint16_t T_PRUEBA[]   = {300, 200, 700, 200, 300};
const uint16_t T_ALARMA[]   = {300, 150, 300, 150, 300, 250, 700};
#define PAT(x) x, sizeof(x) / sizeof(x[0])
enum { V_LISTO, V_CONECTADA, V_PERDIDA, V_SOS_ENVIADO, V_SOS_OK, V_SOS_FALLA, V_AYUDA, V_PRUEBA, V_ALARMA };
const Patron PATRONES[] = {
  {PAT(T_LISTO),     1, 0,   1},
  {PAT(T_CONECTA),   2, 600, 1},
  {PAT(T_PERDIDA),   3, 700, 2},
  {PAT(T_SOS_ENV),   2, 600, 3},
  {PAT(T_SOS_OK),    3, 600, 3},
  {PAT(T_SOS_FALLA), 2, 700, 3},
  {PAT(T_AYUDA),     3, 700, 3},
  {PAT(T_PRUEBA),    2, 700, 2},
  {PAT(T_ALARMA),    3, 800, 3},
};
const Patron* patActual = nullptr;
uint8_t  patIdx = 0, patRep = 0;
bool     enPausa = false;
uint32_t patDesde = 0;
bool     baseConectada = false;

// ---------------- Utilidades de trama ----------------
uint8_t checksum(const char* s) { uint8_t cs = 0; while (*s) cs ^= (uint8_t)*s++; return cs; }

void enviar(const char* body) {
  char frame[96];
  snprintf(frame, sizeof(frame), "$%s*%02X", body, checksum(body));
  mqtt.publish(TOPIC_TX, frame);
  if (strncmp(body, "PONG", 4) != 0) { Serial.print("TX -> "); Serial.println(frame); }
}

bool validar(const char* frame, char* body, size_t n) {
  size_t len = strlen(frame);
  if (len < 5 || frame[0] != '$') return false;
  const char* star = strrchr(frame, '*');
  if (!star || (size_t)(star - frame - 1) >= n) return false;
  size_t bl = star - frame - 1;
  memcpy(body, frame + 1, bl); body[bl] = 0;
  unsigned int cs;
  if (sscanf(star + 1, "%2X", &cs) != 1) return false;
  return cs == checksum(body);
}

// Sin pantalla en la pulsera: la persona percibe los avisos por la vibración.
void mostrarAviso(const char* txt) { Serial.print("[AVISO] "); Serial.println(txt); }

void vibrar(uint8_t id) {
  const Patron* p = &PATRONES[id];
  if (patActual && patActual->prioridad > p->prioridad) return;   // no interrumpe un aviso más importante
  patActual = p; patIdx = 0; patRep = 0; enPausa = false; patDesde = millis();
  digitalWrite(PIN_VIB, HIGH);
}

void controlarVibrador() {
  if (!patActual) return;
  uint32_t dur = enPausa ? patActual->pausa : patActual->t[patIdx];
  if (millis() - patDesde < dur) return;
  patDesde = millis();
  if (enPausa) { enPausa = false; patIdx = 0; digitalWrite(PIN_VIB, HIGH); return; }
  patIdx++;
  if (patIdx >= patActual->n) {                       // terminó una repetición
    digitalWrite(PIN_VIB, LOW);
    if (++patRep >= patActual->reps) { patActual = nullptr; return; }
    enPausa = true; return;
  }
  digitalWrite(PIN_VIB, (patIdx % 2 == 0) ? HIGH : LOW);
}

// Enlace con la base: la base manda $PING cada 2 s. 7 s sin mensajes = conexión perdida.
void vigilarEnlace() {
  bool ahora = mqtt.connected() && ultimoRxBase && millis() - ultimoRxBase < 7000;
  if (ahora && !baseConectada)  { baseConectada = true;  vibrar(V_CONECTADA); mostrarAviso("CONECTADA con la base"); }
  if (!ahora && baseConectada)  { baseConectada = false; vibrar(V_PERDIDA);   mostrarAviso("SIN CONEXION con la base"); }
}

// ---------------- Recepción de comandos de la base ----------------
void onMqtt(char* topic, byte* payload, unsigned int len) {
  char frame[96], body[96];
  if (len >= sizeof(frame)) return;
  memcpy(frame, payload, len); frame[len] = 0;
  if (!validar(frame, body, sizeof(body))) { Serial.println("RX descartada (formato/checksum)"); return; }
  ultimoRxBase = millis();
  if (strncmp(body, "PING", 4) != 0) { Serial.print("RX <- "); Serial.println(frame); }   // PING cada 2 s: sin imprimir

  char cmd[6]; unsigned long seq; int a, b, c;
  if (sscanf(body, "%5[A-Z],%lu", cmd, &seq) < 2) return;

  if (strcmp(cmd, "ACK") == 0) {
    if (sosActivo && seq == sosSeq) {
      sosActivo = false; vibrar(V_SOS_OK);
      mostrarAviso("SOS RECIBIDO por la base");
    }
    return;
  }
  if (strcmp(cmd, "PING") == 0) {                // latido de enlace (no usa secuencia)
    unsigned long t; char resp[40];
    if (sscanf(body, "PING,%lu,%lu", &seq, &t) == 2) { snprintf(resp, sizeof(resp), "PONG,%04lu,%lu", seq, t); enviar(resp); }
    return;
  }
  if (seq == 1) lastRxSeq = 0;                   // la base se reinició
  if ((int32_t)seq <= lastRxSeq) { Serial.println("RX descartada (secuencia repetida)"); return; }
  lastRxSeq = seq;

  char resp[40];
  if (strcmp(cmd, "VIB") == 0 && sscanf(body, "VIB,%lu,%d", &seq, &a) == 2 && a >= 1 && a <= 4) {
    if (a == 1)      vibrar(V_SOS_OK);
    else if (a == 2) { vibrar(V_AYUDA);  mostrarAviso("AYUDA EN CAMINO"); }
    else if (a == 3) { vibrar(V_PRUEBA); mostrarAviso("PRUEBA de vibracion"); }
    else             { vibrar(V_ALARMA); mostrarAviso("ALARMA de pulso"); }
    snprintf(resp, sizeof(resp), "ACK,%04lu", seq); enviar(resp);
  } else if (strcmp(cmd, "CFG") == 0 && sscanf(body, "CFG,%lu,%d,%d,%d", &seq, &a, &b, &c) == 4
             && a >= 30 && b <= 220 && a < b && c >= 1 && c <= 60) {
    hrMin = a; hrMax = b; tConf = c;
    snprintf(resp, sizeof(resp), "ACK,%04lu", seq); enviar(resp);
    mostrarAviso("UMBRAL ACTUALIZADO");
  } else {
    Serial.println("Comando fuera de la lista blanca");
  }
}

// ---------------- Tareas ----------------
void ponerLED(uint8_t amp) {
  ledAmp = amp;
  sensor.setPulseAmplitudeIR(amp);
  sensor.setPulseAmplitudeRed(amp);
  ignorarHasta = nMuestra + 100;      // 1 s sin contar latidos (la señal salta)
}

void reiniciarPulso() { latCnt = 0; bpm = 0; spo2 = 0; spo2f = 0; muestraUltLatido = 0; }

// Procesa UNA muestra (llamada para cada muestra del FIFO)
void procesarMuestra(long ir, long red) {
  nMuestra++;
  long irNorm = (long)((float)ir * LED_REF / ledAmp);   // IR equivalente a la intensidad de referencia

  // Contacto con la piel, con histéresis y tiempo de confirmación (en muestras: 50 = 0,5 s)
  static uint16_t sobre = 0, bajo = 0;
  if (irNorm > IR_PUESTA) { bajo = 0; if (sobre < 1000) sobre++; }
  else if (irNorm < IR_SACADA) { sobre = 0; if (bajo < 1000) bajo++; }
  else { sobre = 0; bajo = 0; }
  if (!contacto && sobre > 50)  { contacto = true;  reiniciarPulso(); Serial.println("Pulsera PUESTA"); }
  if (contacto  && bajo  > 100) { contacto = false; reiniciarPulso(); ponerLED(LED_REF); Serial.println("Pulsera SACADA"); }
  if (!contacto) return;

  // Mínimos y máximos entre latidos (para SpO2)
  redMin = min(redMin, red); redMax = max(redMax, red);
  irMin  = min(irMin, ir);   irMax  = max(irMax, ir);

  if (checkForBeat(ir) && nMuestra > ignorarHasta) {
    if (muestraUltLatido) {
      float bpmInst = 6000.0 / (nMuestra - muestraUltLatido);   // 100 muestras = 1 s
      bool valido = bpmInst > 35 && bpmInst < 210;
      if (valido && latCnt >= 2 && fabs(bpmInst - bpm) > bpm * 0.30) valido = false;  // latido falso
      if (valido) {
        latidos[latIdx++] = (uint8_t)bpmInst; latIdx %= N_LAT;
        if (latCnt < N_LAT) latCnt++;
        uint16_t suma = 0; for (uint8_t i = 0; i < latCnt; i++) suma += latidos[i];
        bpm = suma / latCnt;
        latidoNuevo = true;
        // SpO2 por relación de componentes pulsátiles (AC/DC). Referencial, no es equipo médico.
        if (redMax > redMin && irMax > irMin) {
          float R = ((float)(redMax - redMin) / redMax) / ((float)(irMax - irMin) / irMax);
          float est = constrain(110.0 - 25.0 * R, 80.0, 100.0);
          spo2f = (spo2f == 0) ? est : spo2f * 0.8 + est * 0.2;
          spo2 = (uint8_t)(spo2f + 0.5);
        }
      } else if (latCnt < 2) {
        latCnt = 0;                    // al inicio, si el intervalo es raro, empieza de nuevo
      }
    }
    muestraUltLatido = nMuestra;
    redMin = irMin = 0x7FFFFFFF; redMax = irMax = 0;
  }
  // Sin latidos válidos por 3 s: el valor ya no es confiable
  if (muestraUltLatido && nMuestra - muestraUltLatido > 300) { bpm = 0; latCnt = 0; }
}

// Inicia (o reinicia) el MAX30102 y muestra un diagnóstico en el Monitor Serie
bool iniciarSensor() {
  Wire.end();
  Wire.begin(PIN_SDA, PIN_SCL);
  sensorOK = sensor.begin(Wire, I2C_SPEED_FAST);
  if (!sensorOK) {
    Wire.beginTransmission(0x57);
    uint8_t err = Wire.endTransmission();
    Serial.printf("ERROR: MAX30102 no responde (I2C 0x57, codigo %u). Revisa VIN-3V3, GND, SDA-D8, SCL-D5"
                  " y el puente 1V8/3V3 del modulo.\n", err);
    return false;
  }
  // LED, promedio 4, modo rojo+IR, 400 muestras/s (=100 Hz efectivos), ancho 411 us, rango 4096
  sensor.setup(LED_REF, 4, 2, 400, 411, 4096);
  ponerLED(LED_REF);
  Serial.printf("MAX30102 OK (PartID 0x%02X, rev %u)\n", sensor.readPartID(), sensor.getRevisionID());
  return true;
}

void leerSensor() {
  static uint32_t tReintento = 0, tUltMuestra = millis();
  if (!sensorOK) {                                   // sin sensor: informa "sin contacto" y reintenta cada 5 s
    contacto = false; bpm = 0; spo2 = 0;
    if (millis() - tReintento > 5000) { tReintento = millis(); if (iniciarSensor()) tUltMuestra = millis(); }
    return;
  }
  uint16_t nuevas = sensor.check();                  // trae todas las muestras nuevas del FIFO
  if (nuevas) tUltMuestra = millis();
  else if (millis() - tUltMuestra > 1500) {          // 1,5 s sin muestras: el sensor se colgó
    Serial.println("AVISO: el MAX30102 dejo de entregar muestras, reiniciandolo...");
    contacto = false; reiniciarPulso();
    sensorOK = iniciarSensor(); tUltMuestra = millis(); tReintento = millis();
    return;
  }
  long irUlt = 0;
  while (sensor.available()) {
    irUlt = sensor.getFIFOIR();
    procesarMuestra(irUlt, sensor.getFIFORed());
    sensor.nextSample();
  }
  // Ganancia automática del LED (cada 1 s, solo con contacto)
  static uint32_t tAg = 0;
  if (contacto && irUlt && millis() - tAg > 1000) {
    tAg = millis();
    if (irUlt < IR_OBJ_MIN && ledAmp < LED_MAX)      ponerLED(min<int>(LED_MAX, ledAmp + 0x10));
    else if (irUlt > IR_OBJ_MAX && ledAmp > 0x08)    ponerLED(max<int>(0x08, ledAmp - 0x10));
  }
#if DEBUG_IR
  static uint32_t tDbg = 0;
  if (millis() - tDbg > 2000) { tDbg = millis();
    Serial.printf("IR=%ld (norm %ld)  LED=0x%02X  contacto=%s  bpm=%u  spo2=%u\n",
                  irUlt, (long)((float)irUlt * LED_REF / ledAmp), ledAmp, contacto ? "SI" : "NO", bpm, spo2); }
#endif
}

void leerBateria() {
#if CON_BATERIA
  static uint32_t t = 0; if (t && millis() - t < 2000) return; t = millis();
  float vbat = analogReadMilliVolts(PIN_BAT) * 2 / 1000.0;   // x2 por el divisor
  if (vbat > 4.4) { battery = 100; return; }                  // cargando por USB/5 V
  float pct = (vbat - 3.30) / (4.20 - 3.30) * 100.0;          // 3,3 V = 0 %  4,2 V = 100 %
  battery = constrain(pct, 0, 100);
#else
  battery = 100;                                              // alimentada por la fuente 5 V
#endif
}

void enviarTelemetria() {
  // En cada latido (para animar el corazón de la base) y como mínimo 1 vez por segundo
  static uint32_t t = 0;
  if (!latidoNuevo && millis() - t < 1000) return;
  if (latidoNuevo && millis() - t < 250) return;      // máx. 4 tramas por segundo
  t = millis();
  uint8_t flags = (contacto ? 0 : 1) | (battery < 20 ? 2 : 0) | (latidoNuevo ? 4 : 0);
  latidoNuevo = false;
  char body[64];
  snprintf(body, sizeof(body), "HR,%04lu,%03u,%02u,%u,%u",
           (unsigned long)seqTx++, contacto ? bpm : 0, spo2, (unsigned)battery, flags);
  enviar(body);
}

void gestionarSOS() {
  bool presionado = digitalRead(PIN_SOS) == LOW;
  if (presionado) {
    if (!sosPresionDesde) sosPresionDesde = millis();
    if (!sosYaDisparado && millis() - sosPresionDesde >= 1000) {
      sosYaDisparado = true;
      sosActivo = true; sosSeq = seqTx++; sosInicio = millis(); sosUltimoEnvio = 0;
      vibrar(V_SOS_ENVIADO);
      Serial.println("SOS activado");
    }
  } else { sosPresionDesde = 0; sosYaDisparado = false; }

  if (sosActivo && millis() - sosUltimoEnvio >= 2000) {
    if (millis() - sosInicio > 30000) {
      sosActivo = false; vibrar(V_SOS_FALLA);
      mostrarAviso("SOS SIN RESPUESTA (30 s)"); return;
    }
    sosUltimoEnvio = millis();
    char body[32]; snprintf(body, sizeof(body), "SOS,%04lu,%03u", (unsigned long)sosSeq, bpm);
    enviar(body);
  }
}

// Conexión inicial (solo en setup): el LED naranjo parpadea mientras conecta
void conectar() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("WiFi");
  while (WiFi.status() != WL_CONNECTED) { digitalWrite(PIN_LED, !digitalRead(PIN_LED)); delay(250); Serial.print("."); }
  Serial.print(" OK  IP: "); Serial.println(WiFi.localIP());
  while (!mqtt.connected()) {
    String id = String(DEVICE_ID "-pulsera-") + String((uint32_t)esp_random(), HEX);
    if (mqtt.connect(id.c_str())) { mqtt.subscribe(TOPIC_RX); Serial.println("MQTT OK (TLS)"); }
    else { errorMqtt(); digitalWrite(PIN_LED, !digitalRead(PIN_LED)); delay(1000); }
  }
  digitalWrite(PIN_LED, HIGH);                                   // conectado: LED apagado
}

// Reconexión SIN bloquear (el SOS y la vibración siguen funcionando mientras tanto)
void mantenerConexion() {
  static uint32_t tWifi = 0, tMqtt = 0;
  if (WiFi.status() != WL_CONNECTED) {
    digitalWrite(PIN_LED, (millis() / 250) % 2);
    if (millis() - tWifi > 5000) { tWifi = millis(); Serial.println("WiFi caido, reintentando..."); WiFi.reconnect(); }
    return;
  }
  if (!mqtt.connected()) {
    digitalWrite(PIN_LED, (millis() / 250) % 2);
    if (millis() - tMqtt > 3000) {
      tMqtt = millis();
      String id = String(DEVICE_ID "-pulsera-") + String((uint32_t)esp_random(), HEX);
      if (mqtt.connect(id.c_str())) { mqtt.subscribe(TOPIC_RX); Serial.println("MQTT OK (TLS)"); }
      else errorMqtt();
    }
    return;
  }
  digitalWrite(PIN_LED, HIGH);
}

// Muestra por qué falló la conexión (p. ej. certificado inválido o sin respuesta del broker)
void errorMqtt() {
  char err[100] = "";
  int codigo = net.lastError(err, sizeof(err));
  Serial.printf("MQTT sin conexion (estado %d, TLS %d: %s)\n", mqtt.state(), codigo, err);
}

void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(PIN_SOS, INPUT_PULLUP);
  pinMode(PIN_VIB, OUTPUT);  digitalWrite(PIN_VIB, LOW);
  pinMode(PIN_LED, OUTPUT);  digitalWrite(PIN_LED, LOW);
#if CON_BATERIA
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_BAT, ADC_11db);
#endif
  iniciarSensor();
  net.setCACert(RAIZ_CA);          // valida que el servidor sea de verdad broker.hivemq.com
  net.setHandshakeTimeout(10);     // segundos (por defecto 120)
  net.setTimeout(10);              // segundos
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  conectar();
  vibrar(V_LISTO);                     // 1 pulso: la pulsera quedó lista (falta enlace con la base)
}

void loop() {
  mantenerConexion();
  mqtt.loop();
  vigilarEnlace();
  leerSensor();
  leerBateria();
  enviarTelemetria();
  gestionarSOS();
  controlarVibrador();
}
