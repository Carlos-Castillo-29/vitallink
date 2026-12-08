# VitalLink · App del cuidador (Android, Kotlin) — v2.1

App Android para el cuidador del sistema VitalLink (pulsera XIAO ESP32-S3 + base ESP32 + app).
Se conecta por MQTT cifrado (TLS) a `broker.hivemq.com:8883`, muestra el pulso en vivo y avisa con notificación,
sonido de alarma y vibración cuando la base pasa a **SOS** o **ALARMA**, aunque la app esté cerrada.

**Novedades v2.1**
- Login de cuidadores (crear cuenta / ingresar / cerrar sesión). Sin sesión abierta no se monitorea.
- Base de datos SQLite local (`vitallink.db`): cuentas, cada pulso válido y cada evento. Se guardan 30 días.
- Historial: consulta por día (mínimo, promedio y máximo, gráfico de 24 h y eventos del día).
- Seguridad: contraseñas con hash PBKDF2-HMAC-SHA256 (100.000 iteraciones, sal aleatoria de 16 bytes),
  bloqueo de 30 s tras 5 intentos fallidos, y datos excluidos de los respaldos en la nube.
- MQTT cifrado con TLS (puerto 8883): se valida la cadena del certificado con las autoridades de Android
  y que el certificado sea de `broker.hivemq.com`.
- Corregido: la app se cerraba al volver a primer plano con el monitoreo activo (ForegroundServiceDidNotStartInTimeException).

## Abrir y compilar
- Android Studio 2026.2 o superior (trae el JDK 25). **File → Open** → esta carpeta → esperar el Gradle sync → **Run ▶**.
- Por consola: `gradlew installDebug` (con el teléfono conectado y la depuración USB activa).
- Versiones: AGP 9.5.3 · Gradle 9.9.3 · Kotlin 2.5.0 · Compose BOM 2026.12.00 · compileSdk 37.2 · targetSdk 34 · minSdk 26 · Paho MQTT 1.2.5.

## Tópicos MQTT (DEVICE_ID por defecto `vitallink-dupla01`, se cambia en Ajustes)
| Tópico | Sentido | Tramas |
|---|---|---|
| `vitallink/<ID>/pulsera` | pulsera → (base y app) | `$HR,seq,bpm,spo2,bat,flags` `$SOS,seq,bpm` `$ACK` `$PONG` |
| `vitallink/<ID>/estado` | base → app | `$EST,estado,bpm,spo2,hrMin,hrMax` (al cambiar y cada 5 s) |
| `vitallink/<ID>/app` | app → base | `$APP,ACK` `$APP,TEST` `$APP,VIB` `$APP,CFG,min,max,t` |
| `vitallink/<ID>/base` | base → pulsera | la app **no** publica aquí (secuencia de comandos de la base) |

Todas las tramas llevan checksum `$CUERPO*CS` (XOR en 2 dígitos hex). La app descarta las que vienen malas.
Se usa con la base **v4.0** y la pulsera **v9.0** (carpeta `2_Arduino`), que también conectan por TLS.
(La base v3.9 sin cifrar también funciona: el broker entrega los mensajes entre los puertos 1883 y 8883.)

## Estructura
| Archivo | Qué hace |
|---|---|
| `Protocolo.kt` | Arma y valida tramas `$CUERPO*CS`. |
| `Enlaces.kt` | `ConexionMqtt`: conexión TLS al broker (verifica el certificado) con reconexión automática cada 5 s. |
| `Monitor.kt` | Recibe tramas, calcula lo que se muestra, historial, eventos y envía los comandos `$APP`. |
| `MonitorService.kt` | Servicio en primer plano (tipo specialUse) + notificaciones de alerta con botón "Atender". |
| `VitalViewModel.kt` | Estados (colores) y modelo de la pantalla. |
| `BaseDatos.kt` | SQLite: tablas `usuarios`, `mediciones` y `eventos`, y las consultas del historial. |
| `Cuentas.kt` | Registro, ingreso (hash PBKDF2 + bloqueo por intentos) y sesión abierta. |
| `Acceso.kt` | Pantalla de ingreso / crear cuenta. |
| `MainActivity.kt` | Pantallas: Inicio (pulso con corazón animado), Historial (gráfico 5 min + registros por día + eventos), Ajustes (sesión, umbrales, dispositivo). |

## Estados (los define la base)
verde NORMAL · amarillo PRE-ALERTA · rojo ALARMA / ALARMA DE PRUEBA · magenta SOS · gris claro ATENDIDA ·
azul DESCONECTADA (la base no recibe a la pulsera, la base no responde en 12 s o el teléfono no tiene conexión).
La pulsera se marca desconectada en la app si pasan 5 s sin tramas.
