package cl.inacap.vitallink

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.withContext
import java.text.SimpleDateFormat
import java.util.Calendar
import java.util.Date
import java.util.Locale

/**
 * Estados que publica la base en vitallink/<ID>/estado ($EST,estado,...).
 * Mismos colores que el LED RGB de la base. [claro] = fondo claro, texto oscuro.
 */
enum class Estado(val titulo: String, val detalle: String, val color: Long, val claro: Boolean = false) {
    NORMAL("Normal", "Pulso dentro del rango", 0xFF1D9150),
    /** Solo de la app: la base dice NORMAL pero la pulsera informa "sin contacto con la piel" (flags & 1). */
    SINCONTACTO("Pulsera no puesta", "El sensor no detecta la piel: no se puede medir el pulso", 0xFFE07B00),
    PREALERTA("Pre-alerta", "Pulso fuera de rango, confirmando…", 0xFFF2C200, claro = true),
    ALARMA("Alarma", "Pulso fuera de rango", 0xFFD2322A),
    PRUEBA("Alarma de prueba", "Alarma iniciada con el botón TEST", 0xFFD2322A),
    SOS("SOS", "Presionó el botón de emergencia", 0xFFC2189C),
    RECONOCIDA("Atendida", "Ayuda en camino", 0xFFD5DBDA, claro = true),
    DESCONECTADA("Desconectada", "No llegan datos", 0xFF2C69CF);

    val esAlarma get() = this == ALARMA || this == SOS || this == PRUEBA

    companion object {
        fun desdeBase(nombre: String): Estado? = when (nombre) {
            "NORMAL" -> NORMAL
            "PRE_ALERTA" -> PREALERTA
            "ALARMA" -> ALARMA
            "PRUEBA" -> PRUEBA
            "SOS" -> SOS
            "RECONOCIDA" -> RECONOCIDA
            "DESCONECTADA" -> DESCONECTADA
            else -> null
        }
    }
}

/** [t] = fecha y hora en ms. [hora] muestra solo la hora si es de hoy, o el día y la hora si es más antiguo. */
data class Evento(val t: Long, val estado: Estado, val motivo: String, val bpm: Int?) {
    val hora: String
        get() {
            val hoy = SimpleDateFormat("yyyyMMdd", Locale.getDefault())
            val formato = if (hoy.format(Date(t)) == hoy.format(Date())) "HH:mm:ss" else "dd/MM HH:mm"
            return SimpleDateFormat(formato, Locale.getDefault()).format(Date(t))
        }
}

/** Lo que muestra la consulta de un día guardado. */
data class ConsultaDia(val inicio: Long, val resumen: Resumen, val eventos: List<Evento>)

/** Una muestra del gráfico: hora (ms) y pulso (null = sin contacto o midiendo). */
data class Muestra(val t: Long, val bpm: Int?)

data class UiState(
    val monitoreando: Boolean = false,
    // conexión con el broker
    val conectado: Boolean = false,
    val conexion: String = "Sin conexión",
    val deviceId: String = ID_POR_DEFECTO,
    // pulsera (tópico .../pulsera)
    val bpm: Int? = null,
    val spo2: Int? = null,
    val bateria: Int? = null,
    val sinContacto: Boolean = false,
    val bateriaBaja: Boolean = false,
    val latidos: Long = 0,                 // sube con cada trama que trae el bit "latido" (flags & 4)
    val ultimaPulseraMs: Long = 0,
    val historial: List<Muestra> = emptyList(),
    // base (tópico .../estado)
    val estadoBase: Estado? = null,
    val ultimaBaseMs: Long = 0,
    val hrMin: Int = 50,
    val hrMax: Int = 120,
    val tConf: Int = 10,
    // lo que se muestra
    val estado: Estado = Estado.DESCONECTADA,
    val detalle: String = "Conectando…",
    val eventos: List<Evento> = emptyList(),
    val sinLeer: Int = 0,
    val alarmaOculta: Boolean = false,
    val ackPendiente: Boolean = false,
    val mensaje: String = "",
    // diagnóstico
    val rx: Int = 0,
    val errores: Int = 0,
    val tramas: List<String> = emptyList(),
    val ahoraMs: Long = System.currentTimeMillis(),
) {
    /** La pulsera se da por desconectada si pasan 5 s sin tramas. */
    val pulseraConectada get() = ultimaPulseraMs > 0 && ahoraMs - ultimaPulseraMs < PULSERA_TIMEOUT_MS
    /** La base publica su estado cada 5 s: 12 s sin noticias = base apagada o sin red. */
    val baseConectada get() = ultimaBaseMs > 0 && ahoraMs - ultimaBaseMs < BASE_TIMEOUT_MS
}

const val ID_POR_DEFECTO = "vitallink-dupla01"
const val PULSERA_TIMEOUT_MS = 5_000L
const val BASE_TIMEOUT_MS = 12_000L
const val VENTANA_HISTORIAL_MS = 5 * 60_000L

/** La lógica vive en [Monitor] (dentro del servicio en primer plano); el ViewModel solo la expone a la interfaz. */
class VitalViewModel(app: Application) : AndroidViewModel(app) {
    val ui: StateFlow<UiState> = Monitor.ui

    fun atender() = Monitor.atender()
    fun probarVibracion() = Monitor.probarVibracion()
    fun alarmaPrueba() = Monitor.alarmaPrueba()
    fun guardarUmbral(min: Int, max: Int, segundos: Int) = Monitor.guardarUmbral(min, max, segundos)
    fun cambiarDispositivo(id: String) = Monitor.cambiarDispositivo(id)
    fun ocultarAlarma() = Monitor.ocultarAlarma()
    fun eventosVistos() = Monitor.eventosVistos()

    /** Lee de la base de datos el día [diasAtras] (0 = hoy, 1 = ayer…). */
    suspend fun consultarDia(diasAtras: Int): ConsultaDia = withContext(Dispatchers.IO) {
        val c = Calendar.getInstance().apply {
            set(Calendar.HOUR_OF_DAY, 0); set(Calendar.MINUTE, 0); set(Calendar.SECOND, 0); set(Calendar.MILLISECOND, 0)
            add(Calendar.DAY_OF_MONTH, -diasAtras)
        }
        val inicio = c.timeInMillis
        c.add(Calendar.DAY_OF_MONTH, 1)
        val fin = c.timeInMillis
        val db = BaseDatos.de(getApplication())
        ConsultaDia(inicio, db.resumen(inicio, fin), db.eventos(inicio, fin, 500))
    }
}
