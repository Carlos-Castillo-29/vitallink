package cl.inacap.vitallink

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.automirrored.filled.List
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewmodel.compose.viewModel
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private val VERDE = Color(0xFF1D9150)
private val NARANJO = Color(0xFFC97F00)
private val ROJO = Color(0xFFD2322A)

class MainActivity : ComponentActivity() {
    /** Cuidador con la sesión abierta; null = mostrar la pantalla de ingreso. */
    private var sesion by mutableStateOf<Usuario?>(null)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        sesion = Cuentas.sesion(this)
        setContent {
            val colores = if (isSystemInDarkTheme()) {
                darkColorScheme(primary = Color(0xFF52C3B5), onPrimary = Color(0xFF08201D))
            } else {
                lightColorScheme(primary = Color(0xFF0E6B62), onPrimary = Color.White)
            }
            MaterialTheme(colorScheme = colores) {
                val u = sesion
                if (u == null) {
                    PantallaAcceso(alIngresar = {
                        sesion = it
                        MonitorService.iniciar(this)
                    })
                } else {
                    App(
                        usuario = u,
                        alDetener = {
                            MonitorService.detener(this)
                            finishAndRemoveTask()
                        },
                        alCerrarSesion = {
                            MonitorService.detener(this)   // sin sesión no se monitorea ni llegan alertas
                            Cuentas.cerrarSesion(this)
                            sesion = null
                        },
                    )
                }
            }
        }
    }

    override fun onStart() {
        super.onStart()
        if (sesion != null) MonitorService.iniciar(this)   // con sesión abierta, la app visible siempre deja el monitoreo corriendo
    }
}

@Composable
fun App(usuario: Usuario, alDetener: () -> Unit, alCerrarSesion: () -> Unit, vm: VitalViewModel = viewModel()) {
    val ui by vm.ui.collectAsStateWithLifecycle()
    var pestana by rememberSaveable { mutableIntStateOf(0) }

    val permiso = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) {}
    LaunchedEffect(Unit) {
        if (Build.VERSION.SDK_INT >= 33) permiso.launch(Manifest.permission.POST_NOTIFICATIONS)
    }
    LaunchedEffect(pestana, ui.sinLeer) { if (pestana == 1) vm.eventosVistos() }

    Box(Modifier.fillMaxSize()) {
        Scaffold(
            topBar = { BarraSuperior(ui) },
            bottomBar = {
                NavigationBar {
                    NavigationBarItem(
                        selected = pestana == 0, onClick = { pestana = 0 },
                        icon = { Icon(Icons.Filled.Home, null) }, label = { Text("Inicio") },
                    )
                    NavigationBarItem(
                        selected = pestana == 1, onClick = { pestana = 1 },
                        icon = {
                            BadgedBox(badge = { if (ui.sinLeer > 0) Badge { Text("${ui.sinLeer}") } }) {
                                Icon(Icons.AutoMirrored.Filled.List, null)
                            }
                        },
                        label = { Text("Historial") },
                    )
                    NavigationBarItem(
                        selected = pestana == 2, onClick = { pestana = 2 },
                        icon = { Icon(Icons.Filled.Settings, null) }, label = { Text("Ajustes") },
                    )
                }
            },
        ) { margen ->
            Box(Modifier.padding(margen)) {
                when (pestana) {
                    0 -> Inicio(ui, vm)
                    1 -> Historial(ui, vm)
                    else -> Ajustes(ui, vm, usuario, alDetener, alCerrarSesion)
                }
            }
        }
        if (ui.estado.esAlarma && !ui.alarmaOculta) PantallaAlarma(ui, vm)
    }
}

@Composable
fun BarraSuperior(ui: UiState) {
    Surface(tonalElevation = 2.dp) {
        Row(
            Modifier.fillMaxWidth().statusBarsPadding().padding(horizontal = 16.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("VitalLink", fontSize = 22.sp, fontWeight = FontWeight.ExtraBold, color = MaterialTheme.colorScheme.primary)
            Spacer(Modifier.width(12.dp))
            Row(Modifier.weight(1f), horizontalArrangement = Arrangement.End, verticalAlignment = Alignment.CenterVertically) {
                Punto(if (ui.conectado) VERDE else NARANJO)
                Spacer(Modifier.width(6.dp))
                Text(if (ui.conectado) "Conectado" else "Sin conexión", style = MaterialTheme.typography.labelLarge)
            }
        }
    }
}

@Composable
fun Punto(color: Color) {
    Box(Modifier.size(9.dp)) { Canvas(Modifier.fillMaxSize()) { drawCircle(color) } }
}

// ---------- Inicio ----------

@Composable
fun Inicio(ui: UiState, vm: VitalViewModel) {
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        TarjetaEstado(ui)
        TarjetaPulso(ui)
        val datosOk = ui.pulseraConectada && !ui.sinContacto
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Dato("SpO₂ (estimado)", if (datosOk) ui.spo2?.takeIf { it > 0 } else null, "%", Modifier.weight(1f))
            Dato("Batería", if (ui.pulseraConectada) ui.bateria else null, "%", Modifier.weight(1f),
                alerta = ui.bateriaBaja)
        }
        Button(
            onClick = vm::atender, enabled = ui.estado.esAlarma && !ui.ackPendiente && ui.conectado,
            modifier = Modifier.fillMaxWidth().height(60.dp),
            colors = ButtonDefaults.buttonColors(containerColor = Color(Estado.SOS.color), contentColor = Color.White),
        ) {
            Text(if (ui.ackPendiente) "Avisando a la pulsera…" else "Atender / Ayuda en camino", fontSize = 18.sp, fontWeight = FontWeight.Bold)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(onClick = { vm.probarVibracion() }, enabled = ui.conectado, modifier = Modifier.weight(1f).height(52.dp)) {
                Text("Probar vibración", textAlign = TextAlign.Center)
            }
            OutlinedButton(onClick = { vm.alarmaPrueba() }, enabled = ui.conectado && !ui.estado.esAlarma, modifier = Modifier.weight(1f).height(52.dp)) {
                Text("Alarma de prueba", textAlign = TextAlign.Center)
            }
        }
        if (ui.mensaje.isNotEmpty()) Text(ui.mensaje, style = MaterialTheme.typography.bodySmall)
        AvisoBateriaOptimizada()
    }
}

@Composable
fun TarjetaEstado(ui: UiState) {
    val e = ui.estado
    val parpadeo = rememberInfiniteTransition(label = "parpadeo").animateFloat(
        initialValue = 1f, targetValue = if (e.esAlarma) 0.6f else 1f,
        animationSpec = infiniteRepeatable(tween(500), RepeatMode.Reverse), label = "alfa",
    )
    val texto = if (e.claro) Color(0xFF1B1B1B) else Color.White
    Surface(
        color = Color(e.color), contentColor = texto, shape = RoundedCornerShape(22.dp),
        modifier = Modifier.fillMaxWidth().alpha(parpadeo.value),
    ) {
        Column(Modifier.padding(18.dp)) {
            Text("Estado de la base", style = MaterialTheme.typography.bodyMedium)
            Text(e.titulo.uppercase(), fontSize = 32.sp, fontWeight = FontWeight.ExtraBold, modifier = Modifier.padding(top = 4.dp))
            Text(ui.detalle)
            Spacer(Modifier.height(8.dp))
            Text(
                "Pulsera: " + when {
                    ui.pulseraConectada -> "conectada"
                    ui.ultimaPulseraMs == 0L -> "esperando datos…"
                    else -> "desconectada (hace ${(ui.ahoraMs - ui.ultimaPulseraMs) / 1000} s)"
                } + "   ·   Base: " + if (ui.baseConectada) "conectada" else "sin respuesta",
                style = MaterialTheme.typography.bodySmall,
            )
        }
    }
}

@Composable
fun TarjetaPulso(ui: UiState) {
    val bpm = ui.bpm ?: 0
    val midiendo = ui.pulseraConectada && !ui.sinContacto && bpm == 0
    val ok = ui.pulseraConectada && !ui.sinContacto && bpm > 0
    val aviso = when {
        ui.ultimaPulseraMs == 0L -> "Esperando datos de la pulsera…"
        !ui.pulseraConectada -> "Pulsera desconectada"
        ui.sinContacto -> "Pulsera no puesta"
        midiendo -> "Midiendo…"
        else -> "Rango normal ${ui.hrMin}–${ui.hrMax} lpm"
    }
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.fillMaxWidth().padding(vertical = 18.dp, horizontal = 12.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text("PULSO", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Row(verticalAlignment = Alignment.CenterVertically) {
                Corazon(ui.latidos, relleno = ok, color = if (ui.pulseraConectada) ROJO else Color.Gray, modifier = Modifier.size(76.dp))
                Spacer(Modifier.width(14.dp))
                Text(if (ok) "$bpm" else "--", fontSize = 76.sp, fontWeight = FontWeight.ExtraBold)
                Text(" lpm", fontSize = 20.sp, modifier = Modifier.padding(top = 30.dp))
            }
            Text(
                aviso, fontWeight = if (ok) FontWeight.Normal else FontWeight.Bold,
                color = if (ok) MaterialTheme.colorScheme.onSurfaceVariant else NARANJO,
            )
        }
    }
}

/** Corazón que "late" (crece y vuelve) cada vez que sube [latidos], es decir, en cada trama con el bit de latido. */
@Composable
fun Corazon(latidos: Long, relleno: Boolean, color: Color, modifier: Modifier) {
    val escala = remember { Animatable(1f) }
    LaunchedEffect(latidos) {
        if (latidos > 0 && relleno) {
            escala.snapTo(1f)
            escala.animateTo(1.28f, tween(90))
            escala.animateTo(1f, tween(260))
        }
    }
    Canvas(modifier.graphicsLayer { scaleX = escala.value; scaleY = escala.value }) {
        val w = size.width
        val h = size.height
        val p = Path().apply {
            moveTo(w * 0.5f, h * 0.92f)
            cubicTo(w * 0.1f, h * 0.65f, w * -0.02f, h * 0.32f, w * 0.2f, h * 0.14f)
            cubicTo(w * 0.36f, h * 0.02f, w * 0.48f, h * 0.12f, w * 0.5f, h * 0.26f)
            cubicTo(w * 0.52f, h * 0.12f, w * 0.64f, h * 0.02f, w * 0.8f, h * 0.14f)
            cubicTo(w * 1.02f, h * 0.32f, w * 0.9f, h * 0.65f, w * 0.5f, h * 0.92f)
            close()
        }
        if (relleno) drawPath(p, color) else drawPath(p, color, style = Stroke(width = 6f))
    }
}

@Composable
fun Dato(titulo: String, valor: Int?, unidad: String, modifier: Modifier, alerta: Boolean = false) {
    Card(modifier) {
        Column(Modifier.padding(12.dp)) {
            Text(titulo.uppercase(), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Row(verticalAlignment = Alignment.Bottom) {
                Text(valor?.toString() ?: "--", fontSize = 28.sp, fontWeight = FontWeight.ExtraBold, color = if (alerta) NARANJO else Color.Unspecified)
                Text(" $unidad", style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(bottom = 6.dp))
            }
            if (alerta) Text("Batería baja", style = MaterialTheme.typography.labelSmall, color = NARANJO)
        }
    }
}

private fun ignoraOptimizacion(ctx: Context) =
    ctx.getSystemService(PowerManager::class.java).isIgnoringBatteryOptimizations(ctx.packageName)

@SuppressLint("BatteryLife")
private fun pedirSinOptimizacion(ctx: Context) {
    try {
        ctx.startActivity(Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}")))
    } catch (e: Exception) {
        ctx.startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS))
    }
}

/** Sin esta excepción, Android puede cortar la conexión con la pantalla apagada y no llegarían las alertas. */
@Composable
fun AvisoBateriaOptimizada() {
    val ctx = LocalContext.current
    var ignora by remember { mutableStateOf(ignoraOptimizacion(ctx)) }
    LifecycleResumeEffect(Unit) {
        ignora = ignoraOptimizacion(ctx)
        onPauseOrDispose { }
    }
    if (ignora) return
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.errorContainer)) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            Text("Para recibir alertas con la pantalla apagada, permite que VitalLink funcione sin restricciones de batería.",
                style = MaterialTheme.typography.bodyMedium)
            Button(onClick = { pedirSinOptimizacion(ctx) }) { Text("Permitir") }
        }
    }
}

// ---------- Alarma a pantalla completa ----------

@Composable
fun PantallaAlarma(ui: UiState, vm: VitalViewModel) {
    val parpadeo = rememberInfiniteTransition(label = "alarma").animateFloat(
        initialValue = 1f, targetValue = 0.55f,
        animationSpec = infiniteRepeatable(tween(500), RepeatMode.Reverse), label = "alfa",
    )
    val bpm = ui.bpm?.takeIf { it > 0 && !ui.sinContacto && ui.pulseraConectada }
    Surface(Modifier.fillMaxSize(), color = Color(ui.estado.color), contentColor = Color.White) {
        Column(
            Modifier.fillMaxSize().systemBarsPadding().padding(28.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp, Alignment.CenterVertically),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Text(
                when (ui.estado) {
                    Estado.SOS -> "¡SOS!"
                    Estado.PRUEBA -> "Alarma de prueba"
                    else -> "¡Alarma de pulso!"
                },
                fontSize = 40.sp, fontWeight = FontWeight.ExtraBold, textAlign = TextAlign.Center,
                modifier = Modifier.alpha(parpadeo.value),
            )
            Text(
                ui.eventos.firstOrNull()?.motivo ?: ui.estado.detalle,
                textAlign = TextAlign.Center, fontSize = 18.sp,
            )
            Text(bpm?.let { "$it lpm" } ?: "--", fontSize = 60.sp, fontWeight = FontWeight.ExtraBold)
            Button(
                onClick = vm::atender, enabled = !ui.ackPendiente && ui.conectado,
                modifier = Modifier.fillMaxWidth().height(64.dp),
                colors = ButtonDefaults.buttonColors(containerColor = Color.White, contentColor = Color.Black),
            ) {
                Text(if (ui.ackPendiente) "Avisando a la pulsera…" else "Atender / Ayuda en camino", fontSize = 19.sp, fontWeight = FontWeight.Bold)
            }
            OutlinedButton(onClick = vm::ocultarAlarma, modifier = Modifier.fillMaxWidth()) {
                Text("Ver detalles", color = Color.White)
            }
        }
    }
}

// ---------- Historial ----------

@Composable
fun Historial(ui: UiState, vm: VitalViewModel) {
    var diasAtras by rememberSaveable { mutableIntStateOf(0) }
    var consulta by remember { mutableStateOf<ConsultaDia?>(null) }
    // Se vuelve a leer al cambiar de día, al llegar un evento nuevo y cada minuto (para el gráfico del día)
    LaunchedEffect(diasAtras, ui.eventos.firstOrNull()?.t, ui.ahoraMs / 60_000) {
        consulta = runCatching { vm.consultarDia(diasAtras) }.getOrNull()
    }
    LazyColumn(contentPadding = PaddingValues(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        item {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Row {
                        Text("Pulso · últimos 5 minutos", style = MaterialTheme.typography.labelLarge, modifier = Modifier.weight(1f))
                        Text("Rango ${ui.hrMin}–${ui.hrMax}", style = MaterialTheme.typography.labelMedium)
                    }
                    Grafico(ui)
                    Row {
                        Text("-5 min", style = MaterialTheme.typography.labelSmall, modifier = Modifier.weight(1f))
                        Text("ahora", style = MaterialTheme.typography.labelSmall)
                    }
                }
            }
        }
        item {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Registros guardados en el teléfono", style = MaterialTheme.typography.labelLarge)
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        OutlinedButton(onClick = { diasAtras++ }, enabled = diasAtras < BaseDatos.DIAS_GUARDADOS - 1) { Text("‹") }
                        Text(
                            when (diasAtras) {
                                0 -> "Hoy"
                                1 -> "Ayer"
                                else -> consulta?.let { SimpleDateFormat("EEE dd/MM/yyyy", Locale.getDefault()).format(Date(it.inicio)) } ?: "…"
                            },
                            textAlign = TextAlign.Center, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f),
                        )
                        OutlinedButton(onClick = { diasAtras-- }, enabled = diasAtras > 0) { Text("›") }
                    }
                    val r = consulta?.resumen
                    if (r == null || r.cantidad == 0) {
                        Text("No hay mediciones guardadas este día.", style = MaterialTheme.typography.bodySmall)
                    } else {
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Cifra("Mínimo", "${r.minimo}", Modifier.weight(1f))
                            Cifra("Promedio", "${r.promedio}", Modifier.weight(1f))
                            Cifra("Máximo", "${r.maximo}", Modifier.weight(1f))
                        }
                        GraficoDia(r, ui.hrMin, ui.hrMax)
                        Row {
                            Text("00:00", style = MaterialTheme.typography.labelSmall, modifier = Modifier.weight(1f))
                            Text("12:00", style = MaterialTheme.typography.labelSmall, modifier = Modifier.weight(1f), textAlign = TextAlign.Center)
                            Text("24:00", style = MaterialTheme.typography.labelSmall, modifier = Modifier.weight(1f), textAlign = TextAlign.End)
                        }
                        Text("${r.cantidad} mediciones · promedio cada 10 min", style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
        }
        val eventos = consulta?.eventos.orEmpty()
        item { Text("Eventos", style = MaterialTheme.typography.titleMedium, modifier = Modifier.padding(top = 8.dp)) }
        if (eventos.isEmpty()) {
            item { Text("Sin eventos este día. Aquí aparecen los SOS, las alarmas y las atenciones, con su hora.") }
        }
        items(eventos) { a ->
            Card(Modifier.fillMaxWidth()) {
                Row(Modifier.height(IntrinsicSize.Min)) {
                    Box(Modifier.width(6.dp).fillMaxHeight()) {
                        Canvas(Modifier.fillMaxSize()) { drawRect(Color(a.estado.color)) }
                    }
                    Column(Modifier.weight(1f).padding(12.dp)) {
                        Text(a.estado.titulo, fontWeight = FontWeight.Bold)
                        Text(a.motivo + (a.bpm?.let { " · $it lpm" } ?: ""), style = MaterialTheme.typography.bodySmall)
                    }
                    Text(a.hora, style = MaterialTheme.typography.labelMedium, modifier = Modifier.padding(12.dp))
                }
            }
        }
    }
}

@Composable
fun Grafico(ui: UiState) {
    val linea = MaterialTheme.colorScheme.onSurface
    val rejilla = MaterialTheme.colorScheme.outlineVariant
    Canvas(Modifier.fillMaxWidth().height(150.dp)) {
        val minY = 30
        val maxY = 200
        fun y(b: Int) = size.height - (b.coerceIn(minY, maxY) - minY) / (maxY - minY).toFloat() * size.height
        fun x(t: Long) = size.width * (1f - (ui.ahoraMs - t).toFloat() / VENTANA_HISTORIAL_MS)
        drawRect(VERDE.copy(alpha = 0.15f), Offset(0f, y(ui.hrMax)), Size(size.width, y(ui.hrMin) - y(ui.hrMax)))
        for (m in 1..4) {   // una línea por minuto
            val xm = size.width * m / 5f
            drawLine(rejilla, Offset(xm, 0f), Offset(xm, size.height), strokeWidth = 1f)
        }
        var anterior: Muestra? = null
        for (m in ui.historial) {
            val b = m.bpm
            val a = anterior
            if (b != null && a?.bpm != null && m.t - a.t < 3_000) {
                drawLine(linea, Offset(x(a.t), y(a.bpm)), Offset(x(m.t), y(b)), strokeWidth = 4f, cap = StrokeCap.Round)
            }
            anterior = m
        }
        ui.historial.lastOrNull { it.bpm != null }?.let { drawCircle(ROJO, 7f, Offset(x(it.t), y(it.bpm!!))) }
    }
}

@Composable
fun Cifra(titulo: String, valor: String, modifier: Modifier) {
    Column(modifier, horizontalAlignment = Alignment.CenterHorizontally) {
        Text(titulo.uppercase(), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(verticalAlignment = Alignment.Bottom) {
            Text(valor, fontSize = 24.sp, fontWeight = FontWeight.ExtraBold)
            Text(" lpm", style = MaterialTheme.typography.labelSmall, modifier = Modifier.padding(bottom = 4.dp))
        }
    }
}

/** Pulso promedio cada 10 minutos a lo largo del día (0 a 24 h). */
@Composable
fun GraficoDia(r: Resumen, hrMin: Int, hrMax: Int) {
    val linea = MaterialTheme.colorScheme.onSurface
    val rejilla = MaterialTheme.colorScheme.outlineVariant
    val bloques = (24 * 3_600_000L / BaseDatos.BLOQUE_MS).toFloat()
    Canvas(Modifier.fillMaxWidth().height(120.dp)) {
        val minY = 30
        val maxY = 200
        fun y(b: Int) = size.height - (b.coerceIn(minY, maxY) - minY) / (maxY - minY).toFloat() * size.height
        fun x(bloque: Int) = size.width * (bloque + 0.5f) / bloques
        drawRect(VERDE.copy(alpha = 0.15f), Offset(0f, y(hrMax)), Size(size.width, y(hrMin) - y(hrMax)))
        for (h in 1..3) {   // una línea cada 6 horas
            val xh = size.width * h / 4f
            drawLine(rejilla, Offset(xh, 0f), Offset(xh, size.height), strokeWidth = 1f)
        }
        var anterior: Pair<Int, Int>? = null
        for (p in r.promedios) {
            val a = anterior
            if (a != null && p.first - a.first == 1) {
                drawLine(linea, Offset(x(a.first), y(a.second)), Offset(x(p.first), y(p.second)), strokeWidth = 3f, cap = StrokeCap.Round)
            } else {
                drawCircle(linea, 3f, Offset(x(p.first), y(p.second)))
            }
            anterior = p
        }
    }
}

// ---------- Ajustes ----------

@Composable
fun Ajustes(ui: UiState, vm: VitalViewModel, usuario: Usuario, alDetener: () -> Unit, alCerrarSesion: () -> Unit) {
    val ctx = LocalContext.current
    var dispositivo by remember { mutableStateOf(ui.deviceId) }
    var min by remember(ui.hrMin) { mutableStateOf(ui.hrMin.toString()) }
    var max by remember(ui.hrMax) { mutableStateOf(ui.hrMax.toString()) }
    var tConf by remember(ui.tConf) { mutableStateOf(ui.tConf.toString()) }
    var mensajeId by remember { mutableStateOf("") }
    var mensaje by remember { mutableStateOf("") }
    val numero = KeyboardOptions(keyboardType = KeyboardType.Number)

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Sesión", style = MaterialTheme.typography.titleSmall)
                Fila("Cuidador", usuario.nombre)
                Fila("Usuario", usuario.usuario)
                OutlinedButton(onClick = alCerrarSesion, modifier = Modifier.fillMaxWidth()) { Text("Cerrar sesión") }
                Text("Al cerrar sesión se detiene el monitoreo y dejan de llegar las alertas.", style = MaterialTheme.typography.bodySmall)
            }
        }
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Umbrales de pulso", style = MaterialTheme.typography.titleSmall)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(min, { min = it }, label = { Text("Mín.") }, keyboardOptions = numero, singleLine = true, modifier = Modifier.weight(1f))
                    OutlinedTextField(max, { max = it }, label = { Text("Máx.") }, keyboardOptions = numero, singleLine = true, modifier = Modifier.weight(1f))
                    OutlinedTextField(tConf, { tConf = it }, label = { Text("Seg.") }, keyboardOptions = numero, singleLine = true, modifier = Modifier.weight(1f))
                }
                Text("Seg. = tiempo fuera de rango antes de la alarma (1 a 60 s).", style = MaterialTheme.typography.bodySmall)
                Button(onClick = {
                    val ok = vm.guardarUmbral(min.toIntOrNull() ?: 0, max.toIntOrNull() ?: 0, tConf.toIntOrNull() ?: 0)
                    mensaje = if (ok) "Enviado a la base (y la base lo reenvía a la pulsera)"
                    else "Revisa los valores: 30 ≤ mín < máx ≤ 220 y 1 ≤ seg ≤ 60"
                }, enabled = ui.conectado, modifier = Modifier.fillMaxWidth()) { Text("Guardar y enviar") }
                if (mensaje.isNotEmpty()) Text(mensaje, style = MaterialTheme.typography.bodySmall)
            }
        }
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text("Dispositivo", style = MaterialTheme.typography.titleSmall)
                OutlinedTextField(dispositivo, { dispositivo = it }, label = { Text("DEVICE_ID") }, singleLine = true, modifier = Modifier.fillMaxWidth())
                OutlinedButton(onClick = {
                    mensajeId = if (vm.cambiarDispositivo(dispositivo)) "Guardado. Reconectando…" else "Usa solo letras, números, - o _"
                }, modifier = Modifier.fillMaxWidth()) { Text("Guardar y reconectar") }
                if (mensajeId.isNotEmpty()) Text(mensajeId, style = MaterialTheme.typography.bodySmall)
                Text("Debe ser igual al DEVICE_ID de la pulsera y la base. Broker $BROKER:$PUERTO (cifrado TLS).",style = MaterialTheme.typography.bodySmall)
            }
        }
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text("Enlace", style = MaterialTheme.typography.titleSmall)
                Fila("Servidor MQTT", ui.conexion)
                Fila("Pulsera", if (ui.pulseraConectada) "conectada" else "sin datos")
                Fila("Base", if (ui.baseConectada) "conectada" else "sin respuesta")
                Fila("Tramas recibidas", "${ui.rx}")
                Fila("Descartadas (checksum)", "${ui.errores}")
                Fila("Segundo plano", if (ignoraOptimizacion(ctx)) "sin restricciones" else "restringido")
                if (!ignoraOptimizacion(ctx)) OutlinedButton(onClick = { pedirSinOptimizacion(ctx) }) { Text("Quitar restricción de batería") }
            }
        }
        Tramas(ui)
        OutlinedButton(onClick = alDetener, modifier = Modifier.fillMaxWidth()) { Text("Detener monitoreo y cerrar") }
        Text("Mientras el monitoreo está activo verás un aviso fijo de VitalLink en la barra de notificaciones.",
            style = MaterialTheme.typography.bodySmall)
    }
}

@Composable
fun Tramas(ui: UiState) {
    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            Text("Tráfico de tramas", style = MaterialTheme.typography.labelLarge)
            if (ui.tramas.isEmpty()) Text("Sin tramas todavía", style = MaterialTheme.typography.bodySmall)
            ui.tramas.take(15).forEach {
                Text(it, fontFamily = FontFamily.Monospace, fontSize = 11.sp,
                    color = if (it.contains("✕")) ROJO else MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
    }
}

@Composable
fun Fila(etiqueta: String, valor: String) {
    Row(Modifier.fillMaxWidth()) {
        Text(etiqueta, modifier = Modifier.weight(1f), color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(valor, fontWeight = FontWeight.SemiBold)
    }
}
