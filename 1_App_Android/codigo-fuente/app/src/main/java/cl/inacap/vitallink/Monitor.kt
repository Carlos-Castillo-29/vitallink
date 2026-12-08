package cl.inacap.vitallink

import android.content.Context
import android.content.SharedPreferences
import android.os.Handler
import android.os.Looper
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Corazón de la app: escucha a la pulsera y a la base por MQTT y envía los comandos de la app.
 * Vive en el proceso mientras corre [MonitorService], así las alertas llegan aunque la app esté cerrada.
 *
 *  - vitallink/<ID>/pulsera  ← $HR, $SOS, $ACK, $PONG (solo lectura: pulso, SpO2, batería, contacto)
 *  - vitallink/<ID>/estado   ← $EST,estado,bpm,spo2,hrMin,hrMax (la base decide el estado)
 *  - vitallink/<ID>/app      → $APP,ACK | $APP,TEST | $APP,VIB | $APP,CFG,min,max,t
 *  La app nunca publica en vitallink/<ID>/base (chocaría con la secuencia de comandos de la base).
 *
 *  Todo se ejecuta en el hilo principal.
 */
object Monitor {
    private val _ui = MutableStateFlow(UiState())
    val ui: StateFlow<UiState> = _ui.asStateFlow()
    private var s: UiState
        get() = _ui.value
        set(v) { _ui.value = v }

    private val main = Handler(Looper.getMainLooper())
    private var conexion: ConexionMqtt? = null
    private var prefs: SharedPreferences? = null
    private var db: BaseDatos? = null
    private var huboBase = false

    /** El servicio se entera aquí de cada cambio de estado (anterior, nuevo, motivo) para notificar. */
    var alCambiarEstado: ((Estado, Estado, String) -> Unit)? = null

    private val tic = object : Runnable {
        override fun run() {
            revisar()
            main.postDelayed(this, 500)
        }
    }

    fun iniciar(ctx: Context) {
        if (s.monitoreando) return
        val p = ctx.applicationContext.getSharedPreferences("vitallink", Context.MODE_PRIVATE)
        prefs = p
        // Lo guardado en el teléfono: eventos anteriores y los últimos 5 minutos de pulso (sobrevive al cierre de la app)
        val base = BaseDatos.de(ctx)
        db = base
        val ahora = System.currentTimeMillis()
        base.borrarAntiguos(ahora - BaseDatos.DIAS_GUARDADOS * 24 * 3_600_000L)
        val guardados = runCatching { base.eventos(limite = 200) to base.medicionesDesde(ahora - VENTANA_HISTORIAL_MS) }.getOrNull()
        if (guardados != null) s = s.copy(eventos = guardados.first, historial = guardados.second)
        s = s.copy(
            monitoreando = true,
            deviceId = p.getString("deviceId", ID_POR_DEFECTO) ?: ID_POR_DEFECTO,
            hrMin = p.getInt("hrMin", 50),
            hrMax = p.getInt("hrMax", 120),
            tConf = p.getInt("tConf", 10),
        )
        conectar()
        main.removeCallbacks(tic)
        main.post(tic)
    }

    fun detener() {
        main.removeCallbacks(tic)
        conexion?.detener()
        conexion = null
        s = s.copy(monitoreando = false, conectado = false, conexion = "Detenido")
    }

    private fun conectar() {
        conexion?.detener()
        val id = s.deviceId
        huboBase = false
        s = s.copy(
            conectado = false, conexion = "Conectando…",
            bpm = null, spo2 = null, bateria = null, sinContacto = false, bateriaBaja = false,
            ultimaPulseraMs = 0, ultimaBaseMs = 0, estadoBase = null,
        )
        val c = ConexionMqtt(arrayOf(tema(id, "pulsera"), tema(id, "estado")))
        conexion = c
        c.iniciar(::recibir) { ok, texto ->
            s = s.copy(conectado = ok, conexion = texto)
            revisar()
        }
    }

    // ---------- tramas recibidas ----------

    private fun recibir(topico: String, cruda: String) {
        val f = Protocolo.leer(cruda)
        val dePulsera = topico.endsWith("/pulsera")
        if (f?.firstOrNull() != "PONG") registrar((if (dePulsera) "P → " else "B → ") + cruda.trim() + if (f == null) "  ✕ CS" else "")
        if (f == null) {                      // checksum o formato malo: se descarta
            s = s.copy(errores = s.errores + 1)
            return
        }
        val ahora = System.currentTimeMillis()
        s = s.copy(rx = s.rx + 1)
        if (dePulsera) {
            s = s.copy(ultimaPulseraMs = ahora)
            when (f[0]) {
                "HR" -> if (f.size >= 6) pulso(f, ahora)
                "SOS" -> f.getOrNull(2)?.toIntOrNull()?.takeIf { it > 0 }?.let { s = s.copy(bpm = it) }
            }
        } else if (f[0] == "EST" && f.size >= 6) {
            val e = Estado.desdeBase(f[1]) ?: return
            val min = f[4].toIntOrNull() ?: s.hrMin
            val max = f[5].toIntOrNull() ?: s.hrMax
            if (min != s.hrMin || max != s.hrMax) prefs?.edit()?.putInt("hrMin", min)?.putInt("hrMax", max)?.apply()
            huboBase = true
            s = s.copy(estadoBase = e, ultimaBaseMs = ahora, hrMin = min, hrMax = max)
            revisar()
        }
    }

    /** $HR,seq,bpm,spo2,bat,flags — flags: 1 = sin contacto, 2 = batería baja, 4 = latido en esta trama. */
    private fun pulso(f: List<String>, ahora: Long) {
        val bpm = f[2].toIntOrNull() ?: 0
        val flags = f[5].toIntOrNull() ?: 0
        val sin = (flags and 1) != 0
        val valido = !sin && bpm in 1..250
        if (valido) db?.guardarMedicion(ahora, bpm, f[3].toIntOrNull(), f[4].toIntOrNull())
        s = s.copy(
            bpm = bpm,
            spo2 = f[3].toIntOrNull(),
            bateria = f[4].toIntOrNull(),
            sinContacto = sin,
            bateriaBaja = (flags and 2) != 0,
            latidos = if ((flags and 4) != 0) s.latidos + 1 else s.latidos,
            historial = s.historial.dropWhile { ahora - it.t > VENTANA_HISTORIAL_MS } + Muestra(ahora, if (valido) bpm else null),
        )
    }

    // ---------- estado mostrado ----------

    private fun revisar() {
        val ahora = System.currentTimeMillis()
        s = s.copy(ahoraMs = ahora)
        if (!s.monitoreando) return
        val (nuevo, motivo) = when {
            !s.conectado -> Estado.DESCONECTADA to "El teléfono no tiene conexión con el servidor MQTT"
            !s.baseConectada -> Estado.DESCONECTADA to
                if (huboBase) "La base no responde (¿apagada o sin WiFi?)" else "Esperando a la base…"
            else -> {
                val e = s.estadoBase ?: Estado.DESCONECTADA
                when {
                    e == Estado.DESCONECTADA -> e to "La base no recibe datos de la pulsera"
                    // Sin contacto la base no puede evaluar el pulso y se queda en NORMAL: la app lo muestra aparte
                    e == Estado.NORMAL && s.pulseraConectada && s.sinContacto -> Estado.SINCONTACTO to Estado.SINCONTACTO.detalle
                    e == Estado.NORMAL && s.pulseraConectada && (s.bpm ?: 0) == 0 -> e to "Midiendo el pulso…"
                    else -> e to e.detalle
                }
            }
        }
        if (s.detalle != motivo) s = s.copy(detalle = motivo)
        if (nuevo != s.estado) cambiar(nuevo, motivo)
        if (s.ackPendiente && !s.estado.esAlarma) s = s.copy(ackPendiente = false)
    }

    private fun cambiar(e: Estado, motivo: String) {
        val anterior = s.estado
        var n = s.copy(estado = e, alarmaOculta = false)
        val registrar = e.esAlarma || e == Estado.RECONOCIDA || (e == Estado.DESCONECTADA && huboBase) ||
            e == Estado.SINCONTACTO ||
            (e == Estado.NORMAL && (anterior.esAlarma || anterior == Estado.RECONOCIDA || anterior == Estado.SINCONTACTO))
        if (registrar) {
            val texto = when (e) {
                Estado.SOS -> "Botón SOS presionado en la pulsera"
                Estado.ALARMA -> "Pulso fuera del rango ${s.hrMin}–${s.hrMax} lpm"
                Estado.PRUEBA -> "Alarma de prueba (TEST)"
                Estado.RECONOCIDA -> "Alerta atendida: ayuda en camino"
                Estado.SINCONTACTO -> "La pulsera se retiró o no toca la piel"
                Estado.NORMAL -> if (anterior == Estado.SINCONTACTO) "Pulsera puesta nuevamente" else "Volvió a la normalidad"
                else -> motivo
            }
            val bpm = s.bpm?.takeIf { it > 0 && !s.sinContacto }
            val evento = Evento(System.currentTimeMillis(), e, texto, bpm)
            db?.guardarEvento(evento)
            n = n.copy(eventos = (listOf(evento) + s.eventos).take(200), sinLeer = s.sinLeer + 1)
        }
        s = n
        alCambiarEstado?.invoke(anterior, e, motivo)
    }

    // ---------- comandos de la app (canal vitallink/<ID>/app) ----------

    fun atender() {
        if (!s.estado.esAlarma) return
        if (enviarApp("APP,ACK", "Atender enviado: la pulsera vibrará \"ayuda en camino\"")) {
            s = s.copy(ackPendiente = true)
            main.postDelayed({ if (s.ackPendiente) s = s.copy(ackPendiente = false) }, 10_000)
        }
    }

    fun probarVibracion() = enviarApp("APP,VIB", "Prueba de vibración enviada")

    fun alarmaPrueba() = enviarApp("APP,TEST", "Alarma de prueba enviada")

    /** 30 ≤ min < max ≤ 220 y 1 ≤ t ≤ 60 (las mismas validaciones de la base y la pulsera). */
    fun guardarUmbral(min: Int, max: Int, segundos: Int): Boolean {
        if (min < 30 || max > 220 || min >= max || segundos !in 1..60) return false
        prefs?.edit()?.putInt("hrMin", min)?.putInt("hrMax", max)?.putInt("tConf", segundos)?.apply()
        s = s.copy(tConf = segundos)
        enviarApp("APP,CFG,$min,$max,$segundos", "Umbrales enviados a la base")
        return true
    }

    fun cambiarDispositivo(id: String): Boolean {
        val limpio = id.trim()
        if (!Regex("^[A-Za-z0-9_-]{1,40}$").matches(limpio)) return false
        prefs?.edit()?.putString("deviceId", limpio)?.apply()
        s = s.copy(deviceId = limpio)
        if (s.monitoreando) conectar()
        return true
    }

    private fun enviarApp(cuerpo: String, ok: String): Boolean {
        val trama = Protocolo.trama(cuerpo)
        val enviado = conexion?.publicar(tema(s.deviceId, "app"), trama) == true
        registrar("App → $trama" + if (enviado) "" else "  (sin conexión)")
        s = s.copy(mensaje = "${hora()}  " + when {
            !enviado -> "No se pudo enviar: sin conexión con el servidor"
            !s.baseConectada -> "$ok (pero la base no responde)"
            else -> ok
        })
        return enviado
    }

    fun ocultarAlarma() {
        s = s.copy(alarmaOculta = true)
    }

    fun eventosVistos() {
        if (s.sinLeer > 0) s = s.copy(sinLeer = 0)
    }

    private fun registrar(linea: String) {
        s = s.copy(tramas = (listOf("${hora()}  $linea") + s.tramas).take(40))
    }

    private fun hora(): String = SimpleDateFormat("HH:mm:ss", Locale.getDefault()).format(Date())
}
