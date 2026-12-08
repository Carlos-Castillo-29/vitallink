package cl.inacap.vitallink

import android.content.Context
import java.security.MessageDigest
import java.security.SecureRandom
import javax.crypto.SecretKeyFactory
import javax.crypto.spec.PBEKeySpec

data class Usuario(val usuario: String, val nombre: String)

sealed interface ResultadoAcceso {
    data class Ok(val usuario: Usuario) : ResultadoAcceso
    data class Error(val texto: String) : ResultadoAcceso
}

/**
 * Login local de cuidadores.
 *  - La contraseña nunca se guarda: se guarda PBKDF2-HMAC-SHA256 (100.000 iteraciones) con una sal aleatoria por usuario.
 *  - Tras 5 intentos fallidos el ingreso se bloquea 30 segundos.
 *  - La sesión abierta queda en las preferencias privadas de la app hasta que el cuidador la cierre.
 * [registrar] e [ingresar] tardan un poco (el hash es lento a propósito): llamarlas fuera del hilo principal.
 */
object Cuentas {
    private const val ITERACIONES = 100_000
    private const val LARGO_HASH = 256
    private const val MAX_FALLOS = 5
    private const val BLOQUEO_MS = 30_000L

    private val USUARIO_VALIDO = Regex("^[A-Za-z0-9_.]{3,20}$")
    private var fallos = 0
    private var bloqueadoHasta = 0L

    fun registrar(ctx: Context, usuario: String, nombre: String, clave: String, repetir: String): ResultadoAcceso {
        val u = usuario.trim()
        val n = nombre.trim()
        return when {
            n.length !in 2..40 -> ResultadoAcceso.Error("Escribe tu nombre (2 a 40 letras)")
            !USUARIO_VALIDO.matches(u) -> ResultadoAcceso.Error("Usuario: 3 a 20 letras, números, punto o guion bajo")
            clave.length < 8 -> ResultadoAcceso.Error("La contraseña debe tener al menos 8 caracteres")
            !clave.any { it.isLetter() } || !clave.any { it.isDigit() } -> ResultadoAcceso.Error("La contraseña debe tener letras y números")
            clave != repetir -> ResultadoAcceso.Error("Las contraseñas no coinciden")
            else -> {
                val sal = ByteArray(16).also { SecureRandom().nextBytes(it) }
                if (BaseDatos.de(ctx).crearUsuario(u, n, sal, hash(clave, sal))) {
                    abrirSesion(ctx, Usuario(u, n))
                } else {
                    ResultadoAcceso.Error("Ese usuario ya existe")
                }
            }
        }
    }

    fun ingresar(ctx: Context, usuario: String, clave: String): ResultadoAcceso {
        val ahora = System.currentTimeMillis()
        if (ahora < bloqueadoHasta) {
            return ResultadoAcceso.Error("Demasiados intentos. Espera ${(bloqueadoHasta - ahora) / 1000 + 1} s")
        }
        val guardada = BaseDatos.de(ctx).buscarUsuario(usuario.trim())
        // Si el usuario no existe igual se calcula un hash, para que la demora no revele qué usuarios existen
        val ok = if (guardada != null) MessageDigest.isEqual(hash(clave, guardada.sal), guardada.hash)
        else { hash(clave, ByteArray(16)); false }
        if (!ok || guardada == null) {
            fallos++
            if (fallos >= MAX_FALLOS) {
                fallos = 0
                bloqueadoHasta = ahora + BLOQUEO_MS
                return ResultadoAcceso.Error("Demasiados intentos. Espera 30 s")
            }
            return ResultadoAcceso.Error("Usuario o contraseña incorrectos")
        }
        fallos = 0
        return abrirSesion(ctx, Usuario(guardada.usuario, guardada.nombre))
    }

    fun hayCuentas(ctx: Context) = BaseDatos.de(ctx).hayUsuarios()

    fun sesion(ctx: Context): Usuario? {
        val p = prefs(ctx)
        val u = p.getString("usuario", null) ?: return null
        return Usuario(u, p.getString("nombre", u) ?: u)
    }

    fun cerrarSesion(ctx: Context) {
        prefs(ctx).edit().clear().apply()
    }

    private fun abrirSesion(ctx: Context, u: Usuario): ResultadoAcceso {
        prefs(ctx).edit().putString("usuario", u.usuario).putString("nombre", u.nombre).apply()
        return ResultadoAcceso.Ok(u)
    }

    private fun prefs(ctx: Context) = ctx.applicationContext.getSharedPreferences("sesion", Context.MODE_PRIVATE)

    private fun hash(clave: String, sal: ByteArray): ByteArray {
        val spec = PBEKeySpec(clave.toCharArray(), sal, ITERACIONES, LARGO_HASH)
        try {
            return SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).encoded
        } finally {
            spec.clearPassword()
        }
    }
}
