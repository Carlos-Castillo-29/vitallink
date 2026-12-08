/*
  VitalLink – NODO 2: ESTACIÓN BASE v4.0 (ESP32 DevKit 30 pines, CH340C, USB-C)
  -----------------------------------------------------------------------------
  Hardware real (comprado):
    - ESP32 DevKit 30 pines (ESP32-WROOM-32, USB-C, CH340C)
      Alimentación: 5 V de la fuente única al pin VIN + GND (abajo a la izquierda).
    - Buzzer ACTIVO 5 V (TMB12A05) manejado con BC547 (base vía 1 kΩ):
        buzzer (+) -> +5 V   |   buzzer (-) -> colector BC547   |   emisor -> GND
    - Baliza: segundo LED RGB de ÁNODO común usando solo el color rojo:
        pata larga -> 3V3 | pata R -> 220 Ω -> D26 | patas G y B sin conectar
      (si usas un LED simple: D26 -> 220 Ω -> pata larga, pata corta a GND y BALIZA_ANODO_COMUN = 0)
    - LED RGB 5 mm ÁNODO común: pata larga a 3V3; R con 220 Ω, G y B con 100 Ω
      (el azul y el verde necesitan menos resistencia para verse bien con 3,3 V)
    - 2 pulsadores 12x12 mm (ACK y TEST)
    - OLED 0,96" 128x64 I2C (SSD1306, 0x3C): VCC 3V3, GND, SDA GPIO21, SCL GPIO22
  La pantalla está en la base: muestra estado, pulso, SpO2, batería de la pulsera y enlace.

  Pines (se evitan GPIO6-11, que son de la memoria flash, y los strapping 0/2/12/15):
    GPIO25 (D25, lado izq.)  -> 1 kΩ -> BC547 -> buzzer activo 5 V
    GPIO26 (D26, lado izq.)  -> 220 Ω -> pata R del LED RGB baliza (pata larga a 3V3)
    GPIO16 (D16, lado der.)  -> R del LED RGB (220 Ω)
    GPIO17 (D17, lado der.)  -> G del LED RGB (100 Ω)
    GPIO18 (D18, lado der.)  -> B del LED RGB (100 Ω)
    GPIO32 (D32, lado izq.)  <- pulsador ACK a GND (INPUT_PULLUP)
    GPIO33 (D33, lado izq.)  <- pulsador TEST a GND (INPUT_PULLUP)
    GPIO21 (D21, lado der.)  -> SDA de la OLED
    GPIO22 (D22, lado der.)  -> SCL de la OLED   (OLED: VCC a 3V3, GND a GND)
  En la placa de 30 pines los números se leen como "D25", "D26", etc.; el código usa
  el número de GPIO, así que no cambia aunque la posición física sea distinta a Cirkit.

  Comandos por el Monitor Serie (simulan los comandos de Telegram):
    umbral 50 120   -> envía $CFG a la pulsera
    ping            -> mide la latencia (RTT) con $PING/$PONG
    vibrar          -> envía $VIB,patrón 3 (prueba)
    estado          -> muestra el estado actual
    rgb             -> prueba el LED RGB (rojo, verde, azul, blanco)
  Botones: ACK = el cuidador confirma | TEST = simula alarma (funciona aunque la
  pulsera aún no esté conectada).

  Telegram real: poner USE_TELEGRAM en 1 y completar BOT_TOKEN y CHAT_ID.

  Cambios v4.0 (seguridad, ISO 27400):
    - MQTT cifrado con TLS: broker.hivemq.com:8883 (antes 1883 sin cifrar), con WiFiClientSecure.
    - Se valida el certificado del servidor con las raíces Amazon Root CA 1 y Starfield Services G2
      (no se usa setInsecure). Si el certificado no es válido, la base no se conecta.
    - El saludo TLS tiene un límite de 10 s para no dejar la base bloqueada si la red está mala.
    - Funciona junto a la pulsera v9.0 y la app v2.1 (también con equipos en 1883: el broker es el mismo).

  Cambios v3.9 (app Android del cuidador):
    - Publica su estado en vitallink/<ID>/estado cada vez que cambia y cada 5 s:
        $EST,estado,bpm,spo2,hrMin,hrMax*CS   estado = NORMAL | PRE_ALERTA | ALARMA | SOS |
                                              RECONOCIDA | DESCONECTADA | PRUEBA (alarma del botón TEST)
    - Escucha vitallink/<ID>/app y acepta solo esta lista blanca (checksum obligatorio):
        $APP,ACK*CS  = botón ACK      $APP,TEST*CS = botón TEST
        $APP,VIB*CS  = $VIB,..,3 a la pulsera
        $APP,CFG,min,max,t*CS = cmdCfg (30 <= min < max <= 220, 1 <= t <= 60)
      La app nunca publica en .../base: los comandos a la pulsera los sigue numerando solo la base.
    - Los mensajes de la app no cuentan como datos de la pulsera (no reinician la supervisión de enlace).

  Cambios v3.8 (vibración de la pulsera):
    - Envía $PING cada 2 s: la pulsera lo usa para vibrar al conectarse o perder la conexión.
    - En ALARMA real pide a la pulsera el patrón de alarma ($VIB,..,4) y lo repite cada 15 s hasta el ACK.
    - El botón TEST también hace vibrar la pulsera (patrón de prueba, $VIB,..,3).
  Cambios v3.7 (LED RGB de estado):
    - El LED ya no queda "pegado" cuando se cae el WiFi/MQTT: la reconexión no bloquea el programa
      y el LED parpadea en azul mientras no hay red.
    - Pulso 0 (pulsera puesta pero aún midiendo) ya no dispara PRE-ALERTA/ALARMA falsas.
    - Pulsera conectada pero sin contacto o midiendo: verde parpadeando lento.
    - TEST se distingue de una alarma real: rojo/azul alternado.
    - DESCONECTADA a los 5 s sin datos (antes 10 s). ATENDIDA vuelve a NORMAL a los 15 s si el pulso está bien.
    Tabla de colores:  verde fijo = normal | verde parpadeo lento = sin contacto / midiendo
                       amarillo = pre-alerta | rojo parpadeo = alarma | rojo/azul = prueba (TEST)
                       magenta parpadeo = SOS | blanco = atendida | azul fijo = pulsera desconectada
                       azul parpadeo rápido = base sin WiFi/MQTT
  Cambios v3.6:
    - Corazón animado junto al pulso: late con cada latido que informa la pulsera v7
      (bit 4 de flags). Con una pulsera antigua late al ritmo del BPM recibido.
    - Pantalla más fluida: I2C a 400 kHz y refresco cada 40 ms (antes 300 ms).
    - Mientras la pulsera aún calcula el pulso muestra "--" y "Midiendo...".
  Cambios v3.1:
    - TEST ya no se anula cuando todavía no llegan datos de la pulsera.
    - Se quitó el #include <esp_wifi.h> (solo se usaba en la simulación).
  Cambios v3.5:
    - Baliza con LED RGB de ánodo común (rojo, se enciende con LOW): BALIZA_ANODO_COMUN.
  Cambios v3.4:
    - El relé se reemplaza por un LED baliza directo en GPIO26 (parpadea en ALARMA/SOS).
    - LED RGB de ánodo común (RGB_ANODO_COMUN = 1) y se apaga apenas arranca.
  Cambios v3.3:
    - LED RGB: opción RGB_ANODO_COMUN para LEDs de ánodo común y comando serie "rgb"
      que prueba los tres colores (rojo, verde, azul) por 1 s cada uno.
  Cambios v3.2:
    - Pantalla rediseñada: textos que no se cortan ni se encimen, estado + WiFi arriba,
      pulso en grande con "lpm", "--" cuando no hay datos y avisos claros abajo.
*/
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define USE_TELEGRAM 0
#if USE_TELEGRAM
#include <UniversalTelegramBot.h>
const char* BOT_TOKEN = "PEGAR_TOKEN_DEL_BOT";
const char* CHAT_ID   = "PEGAR_CHAT_ID";      // único chat autorizado (lista blanca)
WiFiClientSecure tlsClient;
UniversalTelegramBot bot(BOT_TOKEN, tlsClient);
#endif

// ---------------- Configuración ----------------
#include "secretos.h"   // WIFI_SSID y WIFI_PASS (no se sube a GitHub: copiar secretos.ejemplo.h como secretos.h)
const char* MQTT_HOST   = "broker.hivemq.com";
const uint16_t MQTT_PORT = 8883;            // MQTT sobre TLS (cifrado)
#define DEVICE_ID "vitallink-dupla01"       // debe ser igual al de la pulsera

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
const char* TOPIC_RX = "vitallink/" DEVICE_ID "/pulsera";  // pulsera -> base
const char* TOPIC_TX = "vitallink/" DEVICE_ID "/base";     // base -> pulsera
const char* TOPIC_EST = "vitallink/" DEVICE_ID "/estado";  // base -> app (estado)
const char* TOPIC_APP = "vitallink/" DEVICE_ID "/app";     // app -> base (comandos, lista blanca)

// ---------------- Pines ----------------
const int PIN_BUZZER = 25;   // vía BC547 (buzzer activo 5 V)
const int PIN_BALIZA = 26;   // pata R del LED RGB baliza (vía 220 Ω)
// Baliza: 1 = LED RGB de ánodo común (pata larga a 3V3, se enciende con LOW)
//         0 = LED simple con la pata corta a GND (se enciende con HIGH)
#define BALIZA_ANODO_COMUN 1
const int PIN_R = 16, PIN_G = 17, PIN_B = 18;
const int PIN_ACK  = 32;
const int PIN_TEST = 33;
const int PIN_SDA = 21, PIN_SCL = 22;   // I2C de la OLED

// Tipo de LED RGB:
//   0 = cátodo común: pata larga a GND  (el color se enciende con HIGH)
//   1 = ánodo común:  pata larga a 3V3  (el color se enciende con LOW)
#define RGB_ANODO_COMUN 1

Adafruit_SSD1306 oled(128, 64, &Wire, -1);

WiFiClientSecure net;   // TLS: cifra todo el tráfico MQTT y valida el certificado del broker
PubSubClient mqtt(net);

// ---------------- Estado ----------------
enum Estado { NORMAL, PRE_ALERTA, ALARMA, SOS, RECONOCIDA, DESCONECTADA };
const char* NOMBRE[] = {"NORMAL", "PRE-ALERTA", "ALARMA", "SOS", "RECONOCIDA", "DESCONECTADA"};
Estado estado = DESCONECTADA;
uint32_t estadoDesde = 0;

uint8_t  hrMin = 50, hrMax = 120, tConf = 10;
uint16_t bpm = 0; uint8_t spo2 = 0, bat = 0, flags = 0;
int32_t  ultimaSeq = -1;
uint32_t rxOk = 0, rxPerdidas = 0, rxError = 0;
uint32_t ultimoRx = 0, fueraDesde = 0;
uint32_t latidoEn = 0, latidoRealEn = 0;   // animación del corazón
uint32_t sosSeqActual = 0;
int32_t  sosAtendido = -1;
bool     avisoDesconexion = false;
bool     alarmaPrueba = false;      // ALARMA iniciada con el botón TEST
bool     sinRed = true;             // base sin WiFi o sin MQTT
uint32_t vibAlarmaEn = 0;           // último aviso de alarma enviado a la pulsera

// Comandos con confirmación ($ACK) y reintentos
uint32_t seqCmd = 1;
struct Pendiente { bool activo; uint32_t seq; char frame[64]; uint32_t enviado; uint8_t intentos; } pend = {false};
uint32_t ultimoRtt = 0;

// ---------------- Utilidades ----------------
uint8_t checksum(const char* s) { uint8_t cs = 0; while (*s) cs ^= (uint8_t)*s++; return cs; }

void publicar(const char* frame) { mqtt.publish(TOPIC_TX, frame); Serial.print("TX -> "); Serial.println(frame); }

void enviarComando(const char* body, uint32_t seq, bool requiereAck) {
  char frame[64];
  snprintf(frame, sizeof(frame), "$%s*%02X", body, checksum(body));
  publicar(frame);
  if (requiereAck) {
    pend.activo = true; pend.seq = seq; strncpy(pend.frame, frame, sizeof(pend.frame));
    pend.enviado = millis(); pend.intentos = 1;
  }
}

void cmdVib(uint8_t patron) {
  char b[32]; uint32_t s = seqCmd++;
  snprintf(b, sizeof(b), "VIB,%04lu,%u", (unsigned long)s, patron); enviarComando(b, s, true);
}
void cmdCfg(uint8_t mn, uint8_t mx, uint8_t t) {
  char b[40]; uint32_t s = seqCmd++;
  snprintf(b, sizeof(b), "CFG,%04lu,%u,%u,%u", (unsigned long)s, mn, mx, t); enviarComando(b, s, true);
  hrMin = mn; hrMax = mx; tConf = t;
}
void enviarLatidoEnlace() {          // $PING sin secuencia cada 2 s (no se muestra en el Monitor Serie)
  static uint32_t t = 0; if (sinRed || millis() - t < 2000) return; t = millis();
  char b[32], f[48]; snprintf(b, sizeof(b), "PING,0000,%lu", (unsigned long)millis());
  snprintf(f, sizeof(f), "$%s*%02X", b, checksum(b)); mqtt.publish(TOPIC_TX, f);
}

void cmdPing() {
  char b[40]; uint32_t s = seqCmd++;
  snprintf(b, sizeof(b), "PING,%04lu,%lu", (unsigned long)s, (unsigned long)millis()); enviarComando(b, s, false);
}
void ackSos(uint32_t seq) {
  char b[24]; snprintf(b, sizeof(b), "ACK,%04lu", (unsigned long)seq);
  char frame[40]; snprintf(frame, sizeof(frame), "$%s*%02X", b, checksum(b)); publicar(frame);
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

void notificar(const String& msg) {
  Serial.print("[ALERTA] "); Serial.println(msg);
#if USE_TELEGRAM
  bot.sendMessage(CHAT_ID, msg, "");
#endif
}

void setEstado(Estado e) {
  if (e == estado) return;
  estado = e; estadoDesde = millis();
  Serial.printf("Estado -> %s\n", NOMBRE[e]);
  if (e == ALARMA) notificar("VitalLink: ALARMA de pulso (" + String(bpm) + " BPM)");
  if (e == SOS)    notificar("VitalLink: SOS activado por la persona (" + String(bpm) + " BPM)");
}

// ---------------- Acciones del cuidador (botones físicos y app) ----------------
void atenderAlerta(const char* origen) {          // botón ACK o $APP,ACK
  if (estado != ALARMA && estado != SOS) return;
  Serial.printf("Cuidador confirma (ACK desde %s)\n", origen);
  if (estado == SOS) sosAtendido = sosSeqActual;
  cmdVib(2);                       // pulsera: "ayuda en camino"
  setEstado(RECONOCIDA);
}

void iniciarPrueba(const char* origen) {          // botón TEST o $APP,TEST
  Serial.printf("TEST: alarma simulada (desde %s)\n", origen);
  setEstado(ALARMA); alarmaPrueba = true;
}

// ---------------- Estado para la app ($EST en .../estado) ----------------
const char* EST_NOMBRE[] = {"NORMAL", "PRE_ALERTA", "ALARMA", "SOS", "RECONOCIDA", "DESCONECTADA"};

void publicarEstado(bool forzar) {                // al cambiar y cada 5 s
  static uint32_t t = 0; static int ultimo = -1;
  if (sinRed) return;
  bool prueba = (estado == ALARMA && alarmaPrueba);
  int id = prueba ? 100 : (int)estado;
  if (!forzar && id == ultimo && millis() - t < 5000) return;
  ultimo = id; t = millis();
  char b[64], f[80];
  snprintf(b, sizeof(b), "EST,%s,%u,%u,%u,%u", prueba ? "PRUEBA" : EST_NOMBRE[estado], bpm, spo2, hrMin, hrMax);
  snprintf(f, sizeof(f), "$%s*%02X", b, checksum(b));
  mqtt.publish(TOPIC_EST, f);
}

// ---------------- Comandos de la app ($APP en .../app, lista blanca) ----------------
void procesarApp(const char* frame) {
  char body[64];
  if (!validar(frame, body, sizeof(body))) { Serial.println("APP descartada (formato/checksum)"); return; }
  Serial.print("APP <- "); Serial.println(frame);
  int a, b, c; char resto;
  if (strcmp(body, "APP,ACK") == 0)       atenderAlerta("app");
  else if (strcmp(body, "APP,TEST") == 0) iniciarPrueba("app");
  else if (strcmp(body, "APP,VIB") == 0)  cmdVib(3);
  else if (sscanf(body, "APP,CFG,%d,%d,%d%c", &a, &b, &c, &resto) == 3
           && a >= 30 && b <= 220 && a < b && c >= 1 && c <= 60) cmdCfg(a, b, c);
  else { Serial.println("APP: comando fuera de la lista blanca"); return; }
  publicarEstado(true);            // la app ve el resultado de inmediato
}

// ---------------- Recepción de tramas de la pulsera ----------------
void onMqtt(char* topic, byte* payload, unsigned int len) {
  char frame[96], body[96];
  if (len >= sizeof(frame)) return;
  memcpy(frame, payload, len); frame[len] = 0;
  if (strcmp(topic, TOPIC_APP) == 0) { procesarApp(frame); return; }   // no cuenta como dato de la pulsera
  if (!validar(frame, body, sizeof(body))) { rxError++; Serial.println("RX descartada (formato/checksum)"); return; }
  ultimoRx = millis();

  char tipo[6]; unsigned long seq;
  if (sscanf(body, "%5[A-Z],%lu", tipo, &seq) < 2) { rxError++; return; }

  if (strcmp(tipo, "HR") == 0 || strcmp(tipo, "SOS") == 0) {
    if (seq == 0 && ultimaSeq > 0) ultimaSeq = -1;   // la pulsera se reinició
    if ((int32_t)seq <= ultimaSeq) {
      // SOS repetido (reintento) se acepta solo si es el mismo evento
      if (!(strcmp(tipo, "SOS") == 0 && seq == sosSeqActual)) { Serial.println("RX descartada (replay)"); return; }
    } else {
      if (ultimaSeq >= 0 && (int32_t)seq > ultimaSeq + 1) rxPerdidas += seq - ultimaSeq - 1;
      ultimaSeq = seq;
    }
    rxOk++;
  }

  if (strcmp(tipo, "HR") == 0) {
    unsigned int b, s, ba, f;
    if (sscanf(body, "HR,%lu,%u,%u,%u,%u", &seq, &b, &s, &ba, &f) == 5 && b <= 220) {
      bpm = b; spo2 = s; bat = ba; flags = f;
      if (f & 4) { latidoEn = latidoRealEn = millis(); }   // la pulsera detectó un latido
      Serial.printf("RX HR: %u BPM | SpO2 %u%% | Bat %u%%%s\n", bpm, spo2, bat, (flags & 1) ? " | SIN CONTACTO" : "");
    }
  } else if (strcmp(tipo, "SOS") == 0) {
    sosSeqActual = seq;
    ackSos(seq);                 // confirma a la pulsera (vibra patrón 1)
    if (estado != SOS && (int32_t)seq != sosAtendido) setEstado(SOS);
  } else if (strcmp(tipo, "ACK") == 0) {
    if (pend.activo && seq == pend.seq) { pend.activo = false; Serial.printf("ACK recibido (%lu)\n", seq); }
  } else if (strcmp(tipo, "PONG") == 0) {
    unsigned long t; if (sscanf(body, "PONG,%lu,%lu", &seq, &t) == 2) { ultimoRtt = millis() - t; if (seq != 0) Serial.printf("RTT = %lu ms\n", (unsigned long)ultimoRtt); }
  }
}

// ---------------- Tareas ----------------
void reintentos() {
  if (!pend.activo || millis() - pend.enviado < 500) return;
  if (pend.intentos >= 3) { pend.activo = false; Serial.println("Comando sin ACK tras 3 intentos"); return; }
  publicar(pend.frame); pend.enviado = millis(); pend.intentos++;
}

void maquinaEstados() {
  static uint32_t t = 0; if (millis() - t < 100) return; t = millis();

  // Supervisión de enlace. Sin datos de la pulsera queda en DESCONECTADA,
  // salvo que haya una ALARMA o SOS activa (así el botón TEST funciona sin pulsera).
  if (ultimoRx == 0 && estado != ALARMA && estado != SOS) { setEstado(DESCONECTADA); return; }
  if (ultimoRx == 0) return;   // alarma de prueba activa sin pulsera: se mantiene hasta ACK
  if (millis() - ultimoRx > 5000 && estado != ALARMA && estado != SOS) {
    setEstado(DESCONECTADA);
    if (!avisoDesconexion && millis() - ultimoRx > 60000) { avisoDesconexion = true; notificar("VitalLink: pulsera desconectada"); }
    return;
  }
  avisoDesconexion = false;
  if (estado == DESCONECTADA) setEstado(NORMAL);

  // Aviso de vibración a la pulsera mientras dure la ALARMA (real: cada 15 s; TEST: una vez)
  if (estado == ALARMA && (vibAlarmaEn == 0 || (!alarmaPrueba && millis() - vibAlarmaEn > 15000))) {
    vibAlarmaEn = millis(); cmdVib(alarmaPrueba ? 3 : 4);
  }
  if (estado != ALARMA) vibAlarmaEn = 0;

  bool contacto = !(flags & 1);
  bool fuera = contacto && bpm > 0 && (bpm < hrMin || bpm > hrMax);   // bpm 0 = aún midiendo

  switch (estado) {
    case NORMAL:
      if (fuera) { fueraDesde = millis(); setEstado(PRE_ALERTA); }
      break;
    case PRE_ALERTA:
      if (!fuera) { fueraDesde = 0; setEstado(NORMAL); }
      else if (millis() - fueraDesde >= tConf * 1000UL) setEstado(ALARMA);
      break;
    case RECONOCIDA:
      if (!fuera && millis() - estadoDesde > 15000) setEstado(NORMAL);
      break;
    default: break;   // ALARMA y SOS se mantienen hasta el ACK del cuidador
  }
}

// LED RGB en modo digital (encendido/apagado). El naranjo de PRE-ALERTA se ve amarillo (R+G).
// El buzzer es ACTIVO: basta con HIGH/LOW, no necesita tone().
void color(uint8_t r, uint8_t g, uint8_t b) {
  bool R = r > 127, G = g > 127, B = b > 127;
#if RGB_ANODO_COMUN
  R = !R; G = !G; B = !B;
#endif
  digitalWrite(PIN_R, R); digitalWrite(PIN_G, G); digitalWrite(PIN_B, B);
}

// Prueba del LED RGB (comando serie "rgb"): rojo, verde, azul y blanco, 1 s cada uno.
void probarRGB() {
  const char* n[] = {"ROJO", "VERDE", "AZUL", "BLANCO"};
  const uint8_t c[4][3] = {{255,0,0},{0,255,0},{0,0,255},{255,255,255}};
  for (int i = 0; i < 4; i++) { Serial.printf("RGB: %s\n", n[i]); color(c[i][0], c[i][1], c[i][2]); delay(1000); }
  color(0, 0, 0);
}

void baliza(bool encendida) {
#if BALIZA_ANODO_COMUN
  digitalWrite(PIN_BALIZA, encendida ? LOW : HIGH);
#else
  digitalWrite(PIN_BALIZA, encendida ? HIGH : LOW);
#endif
}

void actualizarActuadores() {
  static uint32_t t = 0; if (millis() - t < 50) return; t = millis();
  bool parpadeo = (millis() / 250) % 2;
  bool lento = (millis() / 500) % 2;
  if (estado != ALARMA) alarmaPrueba = false;
  if (sinRed && estado != ALARMA && estado != SOS) {          // base sin red: azul parpadeo rápido
    color(0, 0, parpadeo ? 255 : 0); digitalWrite(PIN_BUZZER, LOW); baliza(false); return;
  }
  bool midiendo = (flags & 1) || bpm == 0;
  switch (estado) {
    case NORMAL:       if (midiendo) color(0, lento ? 255 : 0, 0); else color(0, 255, 0);
                       digitalWrite(PIN_BUZZER, LOW); baliza(false); break;
    case PRE_ALERTA:   color(255, 160, 0); digitalWrite(PIN_BUZZER, LOW); baliza(false); break;
    case ALARMA:       if (alarmaPrueba) color(parpadeo ? 255 : 0, 0, parpadeo ? 0 : 255);   // TEST: rojo/azul
                       else color(parpadeo ? 255 : 0, 0, 0);
                       if (parpadeo) digitalWrite(PIN_BUZZER, HIGH); else digitalWrite(PIN_BUZZER, LOW);
                       baliza(parpadeo); break;
    case SOS:          color(parpadeo ? 255 : 0, 0, parpadeo ? 255 : 0);
                       if ((millis() / 120) % 2) digitalWrite(PIN_BUZZER, HIGH); else digitalWrite(PIN_BUZZER, LOW);
                       baliza(parpadeo); break;
    case RECONOCIDA:   color(255, 255, 255); digitalWrite(PIN_BUZZER, LOW); baliza(false); break;
    case DESCONECTADA: color(0, 0, 255);   digitalWrite(PIN_BUZZER, LOW); baliza(false); break;
  }
}

// Pantalla 128x64 (letra tamaño 1 = 6x8 px -> máx. 21 caracteres por línea;
// tamaño 2 = 12x16 px -> máx. 10 caracteres; tamaño 3 = 18x24 px).
// Distribución:  y=0  estado + WiFi | línea | y=14-37 dato principal | y=44 SpO2/Bat | y=56 aviso
const char* ETIQUETA[] = {"NORMAL", "PRE-ALERTA", "ALARMA", "SOS", "ATENDIDA", "SIN PULSERA"};

void textoCentrado(const char* s, uint8_t tam, int16_t y) {
  int16_t ancho = strlen(s) * 6 * tam;
  oled.setTextSize(tam); oled.setCursor(max(0, (128 - ancho) / 2), y); oled.print(s);
}

// Corazón: dos círculos + triángulo. r = 4 (normal, 16x13 px) o 5 (latido, 20x16 px)
void corazon(int16_t cx, int16_t cy, uint8_t r, bool relleno) {
  int16_t yb = cy + r * 2 + r / 3;                       // punta inferior
  if (relleno) {
    oled.fillCircle(cx - r, cy, r, SSD1306_WHITE);
    oled.fillCircle(cx + r, cy, r, SSD1306_WHITE);
    oled.fillTriangle(cx - 2 * r, cy + r / 3, cx + 2 * r, cy + r / 3, cx, yb, SSD1306_WHITE);
  } else {                                               // contorno mientras mide
    oled.drawCircle(cx - r, cy, r, SSD1306_WHITE);
    oled.drawCircle(cx + r, cy, r, SSD1306_WHITE);
    oled.drawLine(cx - 2 * r, cy + 1, cx, yb, SSD1306_WHITE);
    oled.drawLine(cx + 2 * r, cy + 1, cx, yb, SSD1306_WHITE);
  }
}

void actualizarOLED() {
  static uint32_t t = 0; if (millis() - t < 40) return; t = millis();
  bool parpadeo = (millis() / 500) % 2;
  bool hayDatos = (ultimoRx != 0) && estado != DESCONECTADA;
  oled.clearDisplay(); oled.setTextColor(SSD1306_WHITE); oled.setTextWrap(false);

  // Encabezado: estado a la izquierda, WiFi a la derecha, y una línea separadora
  oled.setTextSize(1); oled.setCursor(0, 0); oled.print(ETIQUETA[estado]);
  oled.setCursor(104, 0); oled.print(WiFi.status() == WL_CONNECTED ? "WiFi" : "----");
  oled.drawLine(0, 10, 127, 10, SSD1306_WHITE);

  // Dato principal
  if (estado == ALARMA && (ultimoRx == 0 || alarmaPrueba)) {   // alarma de prueba (TEST)
    textoCentrado("PRUEBA", 2, 16);
    textoCentrado("Alarma de prueba", 1, 34);
  } else if (!hayDatos) {
    textoCentrado("Esperando", 2, 16);
    textoCentrado("datos de la pulsera", 1, 34);
  } else if (flags & 1) {
    textoCentrado("No puesta", 2, 16);
    textoCentrado("Pulsera sin contacto", 1, 34);
  } else {
    char b[6]; if (bpm) snprintf(b, sizeof(b), "%u", bpm); else strcpy(b, "--");
    int16_t ancho = 20 + 6 + strlen(b) * 18 + 4 + 3 * 6;   // corazón + número tamaño 3 + " lpm"
    int16_t x = (128 - ancho) / 2;
    // Sin latidos reales recientes (pulsera antigua): late al ritmo del BPM recibido
    if (bpm >= 30 && millis() - latidoRealEn > 3000 && millis() - latidoEn > 60000UL / bpm) latidoEn = millis();
    uint32_t e = millis() - latidoEn;
    uint8_t r = (bpm && e < 150) ? 5 : 4;                   // "latido": el corazón crece 150 ms
    corazon(x + 10, 22, r, bpm != 0);
    oled.setTextSize(3); oled.setCursor(x + 26, 14); oled.print(b);
    oled.setTextSize(1); oled.setCursor(x + 26 + strlen(b) * 18 + 4, 28); oled.print("lpm");
    if (!bpm) textoCentrado("Midiendo...", 1, 34 + 2);
  }

  // Línea de SpO2 y batería (con "--" mientras no haya datos)
  char l[24];
  if (hayDatos && !(flags & 1)) snprintf(l, sizeof(l), "SpO2 %u%%   Bat %u%%", spo2, bat);
  else if (hayDatos)            snprintf(l, sizeof(l), "SpO2 --   Bat %u%%", bat);
  else                          snprintf(l, sizeof(l), "SpO2 --   Bat --");
  textoCentrado(l, 1, 44);

  // Aviso inferior
  if (estado == SOS)              { if (parpadeo) textoCentrado("SOS! Pulse ACK", 1, 56); }
  else if (estado == ALARMA)      { if (parpadeo) textoCentrado("ALARMA! Pulse ACK", 1, 56); }
  else if (estado == RECONOCIDA)  textoCentrado("Ayuda en camino", 1, 56);
  else { snprintf(l, sizeof(l), "Rango %u-%u lpm", hrMin, hrMax); textoCentrado(l, 1, 56); }
  oled.display();
}

void leerBotones() {
  static bool ackPrev = HIGH, testPrev = HIGH;
  bool ack = digitalRead(PIN_ACK), test = digitalRead(PIN_TEST);
  if (ackPrev == HIGH && ack == LOW) atenderAlerta("boton");
  if (testPrev == HIGH && test == LOW) iniciarPrueba("boton");
  ackPrev = ack; testPrev = test;
}

void leerSerial() {
  if (!Serial.available()) return;
  String l = Serial.readStringUntil('\n'); l.trim();
  int a, b, c = tConf;
  if (l.startsWith("umbral") && sscanf(l.c_str(), "umbral %d %d %d", &a, &b, &c) >= 2 && a >= 30 && b <= 220 && a < b) cmdCfg(a, b, c);
  else if (l == "ping") cmdPing();
  else if (l == "vibrar") cmdVib(3);
  else if (l == "rgb") probarRGB();
  else if (l == "estado") Serial.printf("Estado %s | BPM %u | umbral %u-%u | Rx %lu Perdidas %lu Err %lu | RTT %lu ms\n",
                                        NOMBRE[estado], bpm, hrMin, hrMax, (unsigned long)rxOk, (unsigned long)rxPerdidas, (unsigned long)rxError, (unsigned long)ultimoRtt);
  else Serial.println("Comandos: umbral MIN MAX [s] | ping | vibrar | estado | rgb");
}

#if USE_TELEGRAM
void atenderTelegram() {
  static uint32_t t = 0; if (millis() - t < 2000) return; t = millis();
  int n = bot.getUpdates(bot.last_message_received + 1);
  for (int i = 0; i < n; i++) {
    if (bot.messages[i].chat_id != CHAT_ID) continue;           // lista blanca
    String m = bot.messages[i].text; int a, b;
    if (m == "/ok" && (estado == ALARMA || estado == SOS)) { if (estado == SOS) sosAtendido = sosSeqActual; cmdVib(2); setEstado(RECONOCIDA); bot.sendMessage(CHAT_ID, "Confirmado. La pulsera avisa que la ayuda va en camino.", ""); }
    else if (m == "/estado") bot.sendMessage(CHAT_ID, String("Estado: ") + NOMBRE[estado] + " | " + bpm + " BPM | Bat " + bat + "%", "");
    else if (sscanf(m.c_str(), "/umbral %d %d", &a, &b) == 2 && a >= 30 && b <= 220 && a < b) { cmdCfg(a, b, tConf); bot.sendMessage(CHAT_ID, "Umbral actualizado", ""); }
  }
}
#endif

void mantenerConexion();

// Conexión inicial (bloqueante, solo en setup)
void conectar() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("WiFi");
  while (WiFi.status() != WL_CONNECTED) { color(0, 0, (millis() / 250) % 2 ? 255 : 0); delay(250); Serial.print("."); }
  Serial.println(" OK");
  mantenerConexion();
}

// Reconexión SIN bloquear: el LED, la pantalla y los botones siguen funcionando sin red
void mantenerConexion() {
  static uint32_t tWifi = 0, tMqtt = 0;
  if (WiFi.status() != WL_CONNECTED) {
    sinRed = true;
    if (millis() - tWifi > 5000) { tWifi = millis(); Serial.println("WiFi caído, reintentando..."); WiFi.reconnect(); }
    return;
  }
  if (!mqtt.connected()) {
    sinRed = true;
    if (millis() - tMqtt > 3000) {
      tMqtt = millis();
      String id = String(DEVICE_ID "-base-") + String((uint32_t)esp_random(), HEX);
      if (mqtt.connect(id.c_str())) { mqtt.subscribe(TOPIC_RX); mqtt.subscribe(TOPIC_APP); Serial.println("MQTT OK"); sinRed = false; publicarEstado(true); }
      else {
        char err[100] = "";
        int codigo = net.lastError(err, sizeof(err));   // p. ej. certificado inválido
        Serial.printf("MQTT sin conexión (estado %d, TLS %d: %s), reintentando...\n", mqtt.state(), codigo, err);
      }
    }
    return;
  }
  sinRed = false;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_BALIZA, OUTPUT);
  pinMode(PIN_ACK, INPUT_PULLUP);
  pinMode(PIN_TEST, INPUT_PULLUP);
  pinMode(PIN_R, OUTPUT); pinMode(PIN_G, OUTPUT); pinMode(PIN_B, OUTPUT);
  color(0, 0, 0);   // RGB apagado desde el arranque (con ánodo común, LOW lo encendería)
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW); baliza(false);
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);           // I2C rápido: la pantalla se redibuja en ~25 ms
  oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  oled.clearDisplay(); oled.setTextColor(SSD1306_WHITE); oled.setTextSize(1);
  oled.setCursor(0, 0); oled.print("VitalLink base"); oled.setCursor(0, 16); oled.print("Conectando..."); oled.display();
  net.setCACert(RAIZ_CA);          // valida que el servidor sea de verdad broker.hivemq.com
  net.setHandshakeTimeout(10);     // segundos (por defecto 120: dejaría la base congelada sin red)
  net.setTimeout(10);              // segundos
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  conectar();
#if USE_TELEGRAM
  tlsClient.setCACert(TELEGRAM_CERTIFICATE_ROOT);
#endif
  Serial.println("Comandos: umbral MIN MAX [s] | ping | vibrar | estado | rgb");
}

void loop() {
  mantenerConexion();
  mqtt.loop();
  enviarLatidoEnlace();
  maquinaEstados();
  publicarEstado(false);
  actualizarActuadores();
  actualizarOLED();
  leerBotones();
  leerSerial();
  reintentos();
#if USE_TELEGRAM
  atenderTelegram();
#endif
}
