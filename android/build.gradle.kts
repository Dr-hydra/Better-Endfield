plugins {
    id("com.android.application") version "9.1.1" apply false
    // AGP 9 compiles Kotlin itself, so there is no kotlin-android plugin here.
    // The Compose compiler is still a separate plugin and must match the Kotlin
    // version AGP resolves (KGP 2.2.10 is the default and minimum for AGP 9.0-9.5).
    id("org.jetbrains.kotlin.plugin.compose") version "2.2.10" apply false
}

apply(from = "workspace.gradle.kts")
