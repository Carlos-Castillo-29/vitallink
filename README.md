# VitalLink — Pulsera IoT de monitoreo de pulso y SOS

Sistema IoT para el cuidado de adultos mayores. Una **pulsera** mide el pulso y tiene un botón SOS, una **estación base**
evalúa el estado y da la alarma, y una **app Android** avisa al cuidador aunque esté lejos.

```
 Pulsera (XIAO ESP32-S3)          Estación base (ESP32)             App del cuidador (Android)
 MAX30102 · botón SOS · motor     OLED · LED RGB · buzzer · botones Notificaciones · historial · login
            │                                │                                  │
            └──────────── MQTT cifrado (TLS, puerto 8883) · broker.hivemq.com ─────┘
```

## Contenido del repositorio
| Carpeta | Qué es |
|---|---|
| [`1_App_Android/codigo-fuente`](1_App_Android/codigo-fuente) | App del cuidador v2.1 (Kotlin + Jetpack Compose). Ver su [README](1_App_Android/codigo-fuente/README.md). |
| [`2_Arduino/VitalLink_Pulsera_XIAO_v9`](2_Arduino/VitalLink_Pulsera_XIAO_v9) | Programa de la pulsera v9.0 (Seeed XIAO ESP32-S3 + MAX30102). |
| [`2_Arduino/VitalLink_Base_ESP32_v4_0`](2_Arduino/VitalLink_Base_ESP32_v4_0) | Programa de la estación base v4.0 (ESP32 DevKit). |
| [`2_Arduino/Diagnostico_MAX30102`](2_Arduino/Diagnostico_MAX30102) | Herramienta para revisar la conexión del sensor. |
| [`3_Capturas`](3_Capturas) | Capturas del sistema funcionando. |

## Funciones principales
- Pulso y SpO₂ (referencial) en vivo, con detección de "pulsera no puesta".
- Alarma cuando el pulso sale del rango configurado y botón **SOS** en la pulsera.
- La base muestra el estado con LED, pantalla OLED y buzzer; el cuidador confirma con "Atender / Ayuda en camino"
  y la pulsera vibra para avisar que la ayuda va en camino.
- App: login de cuidadores, notificación con sonido de alarma aunque la app esté cerrada, historial guardado
  30 días en SQLite y consulta por día (mínimo, promedio, máximo y eventos).

## Seguridad (ISO/IEC 27400)
| Medida | Dónde |
|---|---|
| MQTT cifrado con TLS (8883) y validación del certificado del servidor | App, base y pulsera |
| Login con contraseñas guardadas como hash PBKDF2-SHA256 con sal; bloqueo tras 5 intentos | App |
| Tramas con checksum y lista blanca de comandos (la base solo acepta `$APP,ACK/TEST/VIB/CFG`) | Base y pulsera |
| Datos de salud solo en el teléfono, excluidos de respaldos en la nube | App |
| Credenciales WiFi fuera del repositorio (`secretos.h` en `.gitignore`) | Arduino |

Limitación conocida: el broker público `broker.hivemq.com` no tiene usuario ni contraseña; cualquiera que conozca
el DEVICE_ID podría leer o publicar en los tópicos (las tramas falsas se descartan si el checksum o el formato no
calzan). Para un uso real se debe usar un broker privado con autenticación.

## Cómo probarlo
1. **Arduino** (Arduino IDE 2, núcleo ESP32 2.0.17, librerías *PubSubClient*, *SparkFun MAX3010x*,
   *Adafruit SSD1306* y *Adafruit GFX*): en cada carpeta copia `secretos.ejemplo.h` como `secretos.h`, escribe
   tu red WiFi de 2,4 GHz y carga el programa.
   - Pulsera: placa **XIAO_ESP32S3**, *USB CDC On Boot: Enabled*.
   - Base: placa **ESP32 Dev Module**.
2. **App**: abre `1_App_Android/codigo-fuente` en Android Studio y presiona **Run**, o instala
   [`1_App_Android/VitalLink_v2.1.apk`](1_App_Android/VitalLink_v2.1.apk). Crea una cuenta y deja el DEVICE_ID `vitallink-dupla01` (el mismo de los programas).
