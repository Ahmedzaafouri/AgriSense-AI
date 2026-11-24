package com.example.smartdev.ui.theme

import androidx.compose.ui.graphics.Color
import com.example.smartdev.data.GreenhouseState

// Same tokens as apps/web-dashboard/public/styles.css :root
val Green = Color(0xFF79BD43)
val GreenDark = Color(0xFF2E5D43)
val Ink = Color(0xFF16372B)
val Muted = Color(0xFF718178)
val Surface = Color(0xFFFFFFFF)
val Danger = Color(0xFFD45B52)
val Amber = Color(0xFFD69B38)
val Card = Color(0xD6FFFFFF) // rgba(255,255,255,.84)

/** Per-state page colors (body[data-state=...] overrides + banner gradients). */
data class StatePalette(
    val background: Color,
    val accent: Color,
    val line: Color,
    val bannerStart: Color,
    val bannerEnd: Color,
)

fun paletteFor(state: GreenhouseState): StatePalette = when (state) {
    GreenhouseState.Rain -> StatePalette(
        background = Color(0xFFDDE6EC), accent = Color(0xFF4F87A6), line = Color(0xFFCFDBE3),
        bannerStart = Color(0xFF31566A), bannerEnd = Color(0xFF5B87A0),
    )
    GreenhouseState.Flood -> StatePalette(
        background = Color(0xFFD8EBEA), accent = Color(0xFF2A8C94), line = Color(0xFFC6DFDE),
        bannerStart = Color(0xFF246F78), bannerEnd = Color(0xFF58A7A8),
    )
    GreenhouseState.Fire -> StatePalette(
        background = Color(0xFFF7E6DE), accent = Color(0xFFDC6942), line = Color(0xFFEFD2C6),
        bannerStart = Color(0xFF8F2F29), bannerEnd = Color(0xFFDC6942),
    )
    GreenhouseState.Normal, GreenhouseState.Waiting -> StatePalette(
        background = Color(0xFFEDF3ED), accent = Green, line = Color(0xFFDCE6DE),
        bannerStart = Color(0xFF315E48), bannerEnd = Color(0xFF557B53),
    )
}
