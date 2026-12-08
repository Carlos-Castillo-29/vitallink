package cl.inacap.vitallink

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** Pantalla de ingreso. Si todavía no hay cuentas en el teléfono, parte en "Crear cuenta". */
@Composable
fun PantallaAcceso(alIngresar: (Usuario) -> Unit) {
    val ctx = LocalContext.current
    val alcance = rememberCoroutineScope()
    var crear by rememberSaveable { mutableStateOf(false) }
    var revisado by rememberSaveable { mutableStateOf(false) }
    var nombre by rememberSaveable { mutableStateOf("") }
    var usuario by rememberSaveable { mutableStateOf("") }
    var clave by remember { mutableStateOf("") }
    var repetir by remember { mutableStateOf("") }
    var verClave by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }
    var ocupado by remember { mutableStateOf(false) }

    LaunchedEffect(Unit) {
        if (!revisado) {
            crear = !withContext(Dispatchers.IO) { Cuentas.hayCuentas(ctx) }
            revisado = true
        }
    }

    fun enviar() {
        if (ocupado) return
        ocupado = true
        error = ""
        alcance.launch {
            val r = withContext(Dispatchers.Default) {
                if (crear) Cuentas.registrar(ctx, usuario, nombre, clave, repetir) else Cuentas.ingresar(ctx, usuario, clave)
            }
            ocupado = false
            when (r) {
                is ResultadoAcceso.Ok -> alIngresar(r.usuario)
                is ResultadoAcceso.Error -> error = r.texto
            }
        }
    }

    val oculta = if (verClave) VisualTransformation.None else PasswordVisualTransformation()
    val teclado = KeyboardOptions(keyboardType = KeyboardType.Password, imeAction = ImeAction.Next)
    // En el último campo la tecla del teclado dice "Listo" y envía el formulario
    val tecladoFinal = KeyboardOptions(keyboardType = KeyboardType.Password, imeAction = ImeAction.Done)
    val alTerminar = KeyboardActions(onDone = { enviar() })

    Surface(Modifier.fillMaxSize()) {
        Column(
            Modifier.fillMaxSize().systemBarsPadding().imePadding().verticalScroll(rememberScrollState()).padding(28.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp, Alignment.CenterVertically),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Text("VitalLink", fontSize = 40.sp, fontWeight = FontWeight.ExtraBold, color = MaterialTheme.colorScheme.primary)
            Text(
                if (crear) "Crea tu cuenta de cuidador" else "Ingresa con tu cuenta de cuidador",
                style = MaterialTheme.typography.titleMedium,
            )
            if (crear) {
                OutlinedTextField(
                    nombre, { nombre = it }, label = { Text("Nombre") }, singleLine = true,
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Next), modifier = Modifier.fillMaxWidth(),
                )
            }
            OutlinedTextField(
                usuario, { usuario = it.trim() }, label = { Text("Usuario") }, singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii, imeAction = ImeAction.Next),
                modifier = Modifier.fillMaxWidth(),
            )
            OutlinedTextField(
                clave, { clave = it }, label = { Text("Contraseña") }, singleLine = true,
                visualTransformation = oculta, keyboardOptions = if (crear) teclado else tecladoFinal,
                keyboardActions = alTerminar, modifier = Modifier.fillMaxWidth(),
            )
            if (crear) {
                OutlinedTextField(
                    repetir, { repetir = it }, label = { Text("Repetir contraseña") }, singleLine = true,
                    visualTransformation = oculta, keyboardOptions = tecladoFinal, keyboardActions = alTerminar,
                    modifier = Modifier.fillMaxWidth(),
                )
                Text("Mínimo 8 caracteres, con letras y números.", style = MaterialTheme.typography.bodySmall)
            }
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Checkbox(verClave, { verClave = it })
                Text("Mostrar contraseña")
            }
            if (error.isNotEmpty()) Text(error, color = MaterialTheme.colorScheme.error, fontWeight = FontWeight.Bold)
            Button(
                onClick = ::enviar, enabled = !ocupado && revisado,
                modifier = Modifier.fillMaxWidth().height(54.dp),
            ) {
                if (ocupado) CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.dp)
                else Text(if (crear) "Crear cuenta" else "Ingresar", fontSize = 17.sp)
            }
            TextButton(onClick = { crear = !crear; error = ""; clave = ""; repetir = "" }, enabled = !ocupado) {
                Text(if (crear) "Ya tengo cuenta: ingresar" else "Crear una cuenta nueva")
            }
            Text(
                "Las cuentas y los datos se guardan solo en este teléfono. La contraseña se guarda cifrada (hash con sal).",
                style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}
