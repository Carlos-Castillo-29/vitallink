package cl.inacap.vitallink

import android.content.ContentValues
import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import java.util.concurrent.Executors

/**
 * Base de datos local SQLite (vitallink.db), privada de la app:
 *  - usuarios   : cuentas de cuidador (la contraseña se guarda como hash PBKDF2 con sal, nunca en texto plano)
 *  - mediciones : cada pulso válido que manda la pulsera (se borran a los 30 días)
 *  - eventos    : SOS, alarmas, atenciones, desconexiones…
 * Las escrituras de mediciones y eventos van a un hilo aparte para no trabar la pantalla.
 */
class BaseDatos private constructor(ctx: Context) : SQLiteOpenHelper(ctx, "vitallink.db", null, 1) {

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL(
            """CREATE TABLE usuarios (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                usuario TEXT NOT NULL UNIQUE COLLATE NOCASE,
                nombre TEXT NOT NULL,
                sal BLOB NOT NULL,
                hash BLOB NOT NULL,
                creado INTEGER NOT NULL)""",
        )
        db.execSQL("CREATE TABLE mediciones (id INTEGER PRIMARY KEY AUTOINCREMENT, t INTEGER NOT NULL, bpm INTEGER NOT NULL, spo2 INTEGER, bateria INTEGER)")
        db.execSQL("CREATE INDEX idx_mediciones_t ON mediciones(t)")
        db.execSQL("CREATE TABLE eventos (id INTEGER PRIMARY KEY AUTOINCREMENT, t INTEGER NOT NULL, estado TEXT NOT NULL, motivo TEXT NOT NULL, bpm INTEGER)")
        db.execSQL("CREATE INDEX idx_eventos_t ON eventos(t)")
    }

    override fun onUpgrade(db: SQLiteDatabase, anterior: Int, nueva: Int) {}

    // ---------- usuarios ----------

    fun hayUsuarios(): Boolean =
        readableDatabase.rawQuery("SELECT 1 FROM usuarios LIMIT 1", null).use { it.moveToFirst() }

    /** Devuelve false si el nombre de usuario ya existe. */
    fun crearUsuario(usuario: String, nombre: String, sal: ByteArray, hash: ByteArray): Boolean {
        val v = ContentValues().apply {
            put("usuario", usuario)
            put("nombre", nombre)
            put("sal", sal)
            put("hash", hash)
            put("creado", System.currentTimeMillis())
        }
        return writableDatabase.insert("usuarios", null, v) != -1L
    }

    /** (usuario, nombre, sal, hash) o null si no existe. */
    fun buscarUsuario(usuario: String): CuentaGuardada? =
        readableDatabase.rawQuery("SELECT usuario, nombre, sal, hash FROM usuarios WHERE usuario = ?", arrayOf(usuario)).use {
            if (it.moveToFirst()) CuentaGuardada(it.getString(0), it.getString(1), it.getBlob(2), it.getBlob(3)) else null
        }

    // ---------- mediciones y eventos ----------

    fun guardarMedicion(t: Long, bpm: Int, spo2: Int?, bateria: Int?) = enSegundoPlano {
        writableDatabase.insert("mediciones", null, ContentValues().apply {
            put("t", t)
            put("bpm", bpm)
            put("spo2", spo2)
            put("bateria", bateria)
        })
    }

    fun guardarEvento(e: Evento) = enSegundoPlano {
        writableDatabase.insert("eventos", null, ContentValues().apply {
            put("t", e.t)
            put("estado", e.estado.name)
            put("motivo", e.motivo)
            put("bpm", e.bpm)
        })
    }

    fun borrarAntiguos(antesDe: Long) = enSegundoPlano {
        writableDatabase.delete("mediciones", "t < ?", arrayOf(antesDe.toString()))
        writableDatabase.delete("eventos", "t < ?", arrayOf(antesDe.toString()))
    }

    fun medicionesDesde(desde: Long): List<Muestra> =
        readableDatabase.rawQuery("SELECT t, bpm FROM mediciones WHERE t >= ? ORDER BY t", arrayOf(desde.toString())).use {
            buildList { while (it.moveToNext()) add(Muestra(it.getLong(0), it.getInt(1))) }
        }

    /** Eventos entre [desde] y [hasta], del más nuevo al más antiguo. */
    fun eventos(desde: Long = 0, hasta: Long = Long.MAX_VALUE, limite: Int = 200): List<Evento> =
        readableDatabase.rawQuery(
            "SELECT t, estado, motivo, bpm FROM eventos WHERE t >= ? AND t < ? ORDER BY t DESC LIMIT $limite",
            arrayOf(desde.toString(), hasta.toString()),
        ).use {
            buildList {
                while (it.moveToNext()) {
                    val estado = runCatching { Estado.valueOf(it.getString(1)) }.getOrNull() ?: continue
                    add(Evento(it.getLong(0), estado, it.getString(2), if (it.isNull(3)) null else it.getInt(3)))
                }
            }
        }

    /** Resumen de un período: cantidad, mínimo, promedio y máximo del pulso, más el promedio cada 10 minutos. */
    fun resumen(desde: Long, hasta: Long): Resumen {
        val args = arrayOf(desde.toString(), hasta.toString())
        val r = readableDatabase.rawQuery(
            "SELECT COUNT(*), MIN(bpm), ROUND(AVG(bpm)), MAX(bpm) FROM mediciones WHERE t >= ? AND t < ?", args,
        ).use {
            it.moveToFirst()
            Resumen(it.getInt(0), it.getInt(1), it.getInt(2), it.getInt(3), emptyList())
        }
        val puntos = readableDatabase.rawQuery(
            "SELECT (t - $desde) / $BLOQUE_MS AS b, ROUND(AVG(bpm)) FROM mediciones WHERE t >= ? AND t < ? GROUP BY b ORDER BY b", args,
        ).use { buildList { while (it.moveToNext()) add(it.getInt(0) to it.getInt(1)) } }
        return r.copy(promedios = puntos)
    }

    private fun enSegundoPlano(accion: () -> Unit) {
        escritor.execute { runCatching(accion) }
    }

    companion object {
        /** Tamaño de cada punto del gráfico diario. */
        const val BLOQUE_MS = 10 * 60_000L
        const val DIAS_GUARDADOS = 30

        private val escritor = Executors.newSingleThreadExecutor()
        @Volatile private var instancia: BaseDatos? = null

        fun de(ctx: Context): BaseDatos =
            instancia ?: synchronized(this) { instancia ?: BaseDatos(ctx.applicationContext).also { instancia = it } }
    }
}

class CuentaGuardada(val usuario: String, val nombre: String, val sal: ByteArray, val hash: ByteArray)

/** [promedios] = (número de bloque de 10 min desde el inicio del día, promedio de lpm). */
data class Resumen(val cantidad: Int, val minimo: Int, val promedio: Int, val maximo: Int, val promedios: List<Pair<Int, Int>>)
