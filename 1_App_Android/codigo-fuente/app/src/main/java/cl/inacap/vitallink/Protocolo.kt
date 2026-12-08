package cl.inacap.vitallink

/**
 * Tramas VitalLink: $CUERPO*CS, donde CS es el XOR de los caracteres del cuerpo en hexadecimal.
 * Ejemplo: $HR,0001,095,97,99,0*35
 */
object Protocolo {

    fun checksum(cuerpo: String): String =
        cuerpo.fold(0) { x, c -> x xor c.code }.toString(16).uppercase().padStart(2, '0')

    fun trama(cuerpo: String): String = "\$" + cuerpo + "*" + checksum(cuerpo)

    /** Devuelve los campos de la trama, o null si el formato o el checksum no son válidos. */
    fun leer(cruda: String): List<String>? {
        val m = Regex("""^\$([^*]+)\*([0-9A-Fa-f]{2})$""").find(cruda.trim()) ?: return null
        val (cuerpo, cs) = m.destructured
        return if (checksum(cuerpo) == cs.uppercase()) cuerpo.split(",") else null
    }

    fun pad(n: Int, ancho: Int): String = n.toString().padStart(ancho, '0')
}
