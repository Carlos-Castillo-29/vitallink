// AGP 9 ya trae Kotlin integrado: no se aplica org.jetbrains.kotlin.android.
// El plugin de Compose fija la versión de Kotlin (2.5.0) que usa todo el proyecto.
plugins {
    id("com.android.application") version "9.5.3" apply false
    id("org.jetbrains.kotlin.plugin.compose") version "2.5.0" apply false
}
