package cl.inacap.vitallink

import android.os.Handler
import android.os.Looper
import org.eclipse.paho.client.mqttv3.IMqttDeliveryToken
import org.eclipse.paho.client.mqttv3.MqttCallback
import org.eclipse.paho.client.mqttv3.MqttClient
import org.eclipse.paho.client.mqttv3.MqttConnectOptions
import org.eclipse.paho.client.mqttv3.MqttMessage
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence
import java.net.Inet4Address
import java.net.InetAddress
import java.util.UUID
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import javax.net.ssl.HostnameVerifier
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLSocketFactory

const val BROKER = "broker.hivemq.com"
const val PUERTO = 8883   // MQTT sobre TLS (cifrado). El 1883 es sin cifrar.

/** Tópicos: vitallink/<DEVICE_ID>/pulsera | base | estado | app */
fun tema(deviceId: String, hoja: String) = "vitallink/$deviceId/$hoja"

/**
 * El certificado del servidor se valida con las autoridades de confianza de Android (cadena hasta
 * Amazon Root CA 1) y además se comprueba que sea de broker.hivemq.com. Como la conexión se hace a la
 * IP IPv4, la comprobación del nombre se hace aquí contra [BROKER] y no contra la IP.
 */
private val verificarNombre = HostnameVerifier { _, sesion ->
    HttpsURLConnection.getDefaultHostnameVerifier().verify(BROKER, sesion)
}

/**
 * Conexión MQTT cifrada (TLS 1.2+) a broker.hivemq.com:8883, sin usuario, con reconexión automática:
 * si no hay internet al partir o la conexión se corta, reintenta cada 5 s y vuelve a suscribirse.
 * Los avisos (alRecibir y alCambiarConexion) llegan siempre en el hilo principal.
 */
class ConexionMqtt(private val temas: Array<String>) {
    private val main = Handler(Looper.getMainLooper())
    private val hilo = Executors.newSingleThreadScheduledExecutor()
    @Volatile private var cliente: MqttClient? = null
    @Volatile private var detenido = false
    private var alRecibir: (String, String) -> Unit = { _, _ -> }
    private var alCambiar: (Boolean, String) -> Unit = { _, _ -> }

    fun iniciar(alRecibir: (String, String) -> Unit, alCambiarConexion: (Boolean, String) -> Unit) {
        this.alRecibir = alRecibir
        this.alCambiar = alCambiarConexion
        hilo.execute { conectar() }
    }

    private fun aviso(ok: Boolean, texto: String) {
        main.post { if (!detenido) alCambiar(ok, texto) }
    }

    /** Siempre corre en [hilo]. */
    private fun conectar() {
        if (detenido || cliente?.isConnected == true) return
        aviso(false, "Conectando…")
        try {
            cerrarCliente()
            // Muchas redes domésticas no llegan al broker por IPv6: se usa su dirección IPv4 (se resuelve en cada intento)
            val ip = InetAddress.getAllByName(BROKER).firstOrNull { it is Inet4Address }?.hostAddress ?: BROKER
            val c = MqttClient("ssl://$ip:$PUERTO", "vitallink-app-" + UUID.randomUUID().toString().take(8), MemoryPersistence())
            c.setCallback(object : MqttCallback {
                override fun connectionLost(cause: Throwable?) {
                    aviso(false, "Sin conexión, reintentando…")
                    programarReintento()
                }

                override fun messageArrived(topic: String, message: MqttMessage) {
                    val texto = String(message.payload)
                    main.post { if (!detenido) alRecibir(topic, texto) }
                }

                override fun deliveryComplete(token: IMqttDeliveryToken?) {}
            })
            c.connect(MqttConnectOptions().apply {
                isCleanSession = true
                isAutomaticReconnect = false   // la reconexión la maneja programarReintento()
                connectionTimeout = 10
                keepAliveInterval = 20
                socketFactory = SSLSocketFactory.getDefault()
                // Paho compararía el certificado con la IP: se desactiva y se usa verificarNombre (contra BROKER)
                isHttpsHostnameVerificationEnabled = false
                sslHostnameVerifier = verificarNombre
            })
            c.subscribe(temas, IntArray(temas.size))
            cliente = c
            aviso(true, "Conectado (cifrado TLS)")
        } catch (e: Exception) {
            android.util.Log.w("VitalLink", "No se pudo conectar al broker por TLS", e)
            aviso(false, "Sin conexión, reintentando…")
            programarReintento()
        }
    }

    private fun programarReintento() {
        if (detenido) return
        try {
            hilo.schedule({ conectar() }, 5, TimeUnit.SECONDS)
        } catch (e: Exception) {
        }
    }

    private fun cerrarCliente() {
        val c = cliente ?: return
        cliente = null
        try { c.disconnectForcibly(500) } catch (e: Exception) {}
        try { c.close() } catch (e: Exception) {}
    }

    /** Publica (QoS 0). Devuelve false si en este momento no hay conexión. */
    fun publicar(tema: String, texto: String): Boolean {
        val conectado = cliente?.isConnected == true
        if (conectado) hilo.execute {
            try {
                cliente?.publish(tema, MqttMessage(texto.toByteArray()).apply { qos = 0 })
            } catch (e: Exception) {
            }
        }
        return conectado
    }

    fun detener() {
        detenido = true
        try {
            hilo.execute { cerrarCliente() }
        } catch (e: Exception) {
        }
        hilo.shutdown()
    }
}
