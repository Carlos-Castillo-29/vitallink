package cl.inacap.vitallink

import android.Manifest
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.media.AudioAttributes
import android.media.RingtoneManager
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat

/**
 * Servicio en primer plano: mantiene la conexión MQTT ([Monitor]) aunque la app esté en segundo plano
 * o cerrada, y avisa con notificación, sonido de alarma y vibración cuando la base pasa a SOS o ALARMA.
 */
class MonitorService : Service() {

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onCreate() {
        super.onCreate()
        crearCanales()
        primerPlano()
        Monitor.alCambiarEstado = ::alCambiarEstado
        Monitor.iniciar(this)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        // Cada startForegroundService() exige un startForeground(), también cuando el servicio ya estaba corriendo
        // (la app lo llama en cada onStart). Sin esto Android cierra la app a los 10 s
        // (ForegroundServiceDidNotStartInTimeException).
        primerPlano()
        if (intent?.action == ACCION_ATENDER) Monitor.atender()
        return START_STICKY
    }

    private fun primerPlano() {
        ServiceCompat.startForeground(
            this, ID_FIJA, notificacionFija(),
            if (Build.VERSION.SDK_INT >= 34) ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE else 0,
        )
    }

    override fun onDestroy() {
        Monitor.alCambiarEstado = null
        Monitor.detener()
        getSystemService(NotificationManager::class.java).cancel(ID_ALERTA)
        super.onDestroy()
    }

    private fun alCambiarEstado(anterior: Estado, nuevo: Estado, motivo: String) {
        val nm = getSystemService(NotificationManager::class.java)
        if (puedeNotificar()) nm.notify(ID_FIJA, notificacionFija())
        when {
            nuevo.esAlarma && puedeNotificar() -> nm.notify(ID_ALERTA, notificacionAlerta(nuevo, motivo))
            !nuevo.esAlarma && anterior.esAlarma -> nm.cancel(ID_ALERTA)
        }
    }

    private fun puedeNotificar() = Build.VERSION.SDK_INT < 33 ||
        ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED

    private fun abrirApp(): PendingIntent = PendingIntent.getActivity(
        this, 0,
        Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_NEW_TASK),
        PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
    )

    private fun notificacionFija(): Notification {
        val e = Monitor.ui.value.estado
        return NotificationCompat.Builder(this, CANAL_FIJO)
            .setSmallIcon(R.drawable.ic_stat_pulso)
            .setContentTitle("VitalLink vigilando la pulsera")
            .setContentText("Estado: ${e.titulo}")
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setContentIntent(abrirApp())
            .build()
    }

    private fun notificacionAlerta(e: Estado, motivo: String): Notification {
        val bpm = Monitor.ui.value.bpm?.takeIf { it > 0 }?.let { " · $it lpm" } ?: ""
        val atender = PendingIntent.getService(
            this, 1, Intent(this, MonitorService::class.java).setAction(ACCION_ATENDER),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT,
        )
        val n = NotificationCompat.Builder(this, CANAL_ALERTAS)
            .setSmallIcon(R.drawable.ic_stat_pulso)
            .setContentTitle(
                when (e) {
                    Estado.SOS -> "¡SOS! Botón de emergencia presionado"
                    Estado.PRUEBA -> "Alarma de prueba"
                    else -> "¡Alarma de pulso!"
                },
            )
            .setContentText(motivo + bpm)
            .setPriority(NotificationCompat.PRIORITY_MAX)
            .setCategory(NotificationCompat.CATEGORY_ALARM)
            .setVisibility(NotificationCompat.VISIBILITY_PUBLIC)
            .setColor(e.color.toInt())
            .setContentIntent(abrirApp())
            .addAction(0, "Atender / Ayuda en camino", atender)
            .setAutoCancel(true)
            .build()
        n.flags = n.flags or Notification.FLAG_INSISTENT   // el sonido se repite hasta que el cuidador la mire
        return n
    }

    private fun crearCanales() {
        val nm = getSystemService(NotificationManager::class.java)
        nm.deleteNotificationChannel("alertas")   // canal de la versión 1.1 (sin sonido de alarma)
        nm.createNotificationChannel(
            NotificationChannel(CANAL_FIJO, "Monitoreo en segundo plano", NotificationManager.IMPORTANCE_LOW).apply {
                description = "Aviso fijo mientras VitalLink escucha a la pulsera"
                setShowBadge(false)
            },
        )
        nm.createNotificationChannel(
            NotificationChannel(CANAL_ALERTAS, "Alertas SOS y de pulso", NotificationManager.IMPORTANCE_HIGH).apply {
                description = "SOS de la pulsera y alarmas de pulso fuera de rango"
                enableVibration(true)
                vibrationPattern = longArrayOf(0, 600, 300, 600, 300, 600)
                enableLights(true)
                lockscreenVisibility = Notification.VISIBILITY_PUBLIC
                setSound(
                    RingtoneManager.getDefaultUri(RingtoneManager.TYPE_ALARM)
                        ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_NOTIFICATION),
                    AudioAttributes.Builder()
                        .setUsage(AudioAttributes.USAGE_ALARM)
                        .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                        .build(),
                )
            },
        )
    }

    companion object {
        private const val CANAL_FIJO = "monitor"
        private const val CANAL_ALERTAS = "alertas_sos"
        private const val ID_FIJA = 1
        private const val ID_ALERTA = 2
        private const val ACCION_ATENDER = "cl.inacap.vitallink.ATENDER"

        fun iniciar(ctx: Context) {
            ContextCompat.startForegroundService(ctx, Intent(ctx, MonitorService::class.java))
        }

        fun detener(ctx: Context) {
            ctx.stopService(Intent(ctx, MonitorService::class.java))
        }
    }
}
