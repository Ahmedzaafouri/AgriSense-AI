package com.example.smartdev.ui

import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.clipRect
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.drawscope.translate
import androidx.compose.ui.graphics.vector.PathParser
import com.example.smartdev.data.GreenhouseState

private val SunYellow = Color(0xFFFFD76A)
private val FlameOrange = Color(0xFFFFB347)
private val FlameCore = Color(0xFFFFF2A8)

private val Rays = listOf(
    Offset(24f, 3f) to Offset(24f, 10f), Offset(24f, 38f) to Offset(24f, 45f),
    Offset(3f, 24f) to Offset(10f, 24f), Offset(38f, 24f) to Offset(45f, 24f),
    Offset(9f, 9f) to Offset(14f, 14f), Offset(34f, 34f) to Offset(39f, 39f),
    Offset(9f, 39f) to Offset(14f, 34f), Offset(34f, 14f) to Offset(39f, 9f),
)

/** Animated banner icon drawn on a 48×48 grid, like the web's inline SVGs. */
@Composable
fun StateIcon(state: GreenhouseState, animate: Boolean, modifier: Modifier = Modifier) {
    val cloud = remember { PathParser().parsePathString("M14 28a8 8 0 0 1 1-16 11 11 0 0 1 21 3 7 7 0 0 1-1 13z").toPath() }
    val drops = remember { PathParser().parsePathString("M17 33l-2 6M25 33l-2 6M33 33l-2 6").toPath() }
    val wave = remember { PathParser().parsePathString("M-8 22q6-6 12 0t12 0 12 0 12 0 12 0 12 0").toPath() }
    val flame = remember {
        PathParser().parsePathString("M24 44c-9 0-14-6-14-13 0-8 7-12 8-20 4 3 6 7 6 11 2-2 3-5 3-8 6 4 11 10 11 17 0 7-5 13-14 13z").toPath()
    }
    val core = remember { PathParser().parsePathString("M24 44c-4 0-6-3-6-6 0-4 4-6 5-10 3 3 7 6 7 10 0 3-2 6-6 6z").toPath() }

    val loop = rememberInfiniteTransition(label = "icon")
    val spin by loop.animateFloat(0f, 360f, infiniteRepeatable(tween(10_000, easing = LinearEasing)), label = "spin")
    val dropPhase by loop.animateFloat(0f, 12f, infiniteRepeatable(tween(600, easing = LinearEasing)), label = "drops")
    val wave1 by loop.animateFloat(0f, 12f, infiniteRepeatable(tween(1600, easing = LinearEasing)), label = "w1")
    val wave2 by loop.animateFloat(0f, 12f, infiniteRepeatable(tween(1100, easing = LinearEasing)), label = "w2")
    val flick by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(350), RepeatMode.Reverse), label = "flame")
    val flickCore by loop.animateFloat(1f, 0f, infiniteRepeatable(tween(250), RepeatMode.Reverse), label = "core")

    Canvas(modifier) {
        val k = size.minDimension / 48f
        val stroke = Stroke(width = 3f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        scale(k, k, pivot = Offset.Zero) {
            when (state) {
                GreenhouseState.Normal -> {
                    rotate(if (animate) spin else 0f, pivot = Offset(24f, 24f)) {
                        Rays.forEach { (a, b) -> drawLine(SunYellow, a, b, strokeWidth = 3f, cap = StrokeCap.Round) }
                    }
                    drawCircle(SunYellow, 9f, Offset(24f, 24f))
                }
                GreenhouseState.Rain -> {
                    drawPath(cloud, Color.White.copy(alpha = .25f))
                    drawPath(cloud, Color.White, style = stroke)
                    drawPath(
                        drops, Color.White,
                        style = Stroke(
                            width = 3f, cap = StrokeCap.Round,
                            pathEffect = PathEffect.dashPathEffect(floatArrayOf(4f, 8f), if (animate) -dropPhase else 0f),
                        ),
                    )
                }
                GreenhouseState.Flood -> clipRect(0f, 0f, 48f, 48f) {
                    translate(left = if (animate) wave1 else 0f) { drawPath(wave, Color.White, style = stroke) }
                    translate(left = if (animate) wave2 else 0f, top = 10f) {
                        drawPath(wave, Color.White.copy(alpha = .7f), style = stroke)
                    }
                }
                GreenhouseState.Fire -> {
                    val base = Offset(24f, 44f)
                    val f = if (animate) flick else .5f
                    val c = if (animate) flickCore else .5f
                    rotate(-3f + 6f * f, base) {
                        scale(.92f + .12f * f, .88f + .2f * f, base) { drawPath(flame, FlameOrange) }
                    }
                    rotate(-3f + 6f * c, base) {
                        scale(.92f + .12f * c, .88f + .2f * c, base) { drawPath(core, FlameCore) }
                    }
                }
                GreenhouseState.Waiting -> Unit
            }
        }
    }
}
