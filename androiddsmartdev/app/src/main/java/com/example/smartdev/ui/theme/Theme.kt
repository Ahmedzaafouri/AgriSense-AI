package com.example.smartdev.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

// The web dashboard has a single light look, so the app does too.
private val AgriColorScheme = lightColorScheme(
    primary = Green,
    secondary = GreenDark,
    tertiary = Amber,
    background = Color(0xFFEDF3ED),
    surface = Surface,
    onPrimary = Surface,
    onBackground = Ink,
    onSurface = Ink,
    error = Danger,
)

@Composable
fun SmartDevTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = AgriColorScheme,
        typography = Typography,
        content = content,
    )
}
