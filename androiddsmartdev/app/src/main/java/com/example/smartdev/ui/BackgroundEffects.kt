package com.example.smartdev.ui

import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.keyframes
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.BlendMode
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.CompositingStrategy
import androidx.compose.ui.graphics.Paint
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.geometry.Rect
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.unit.dp
import com.example.smartdev.data.GreenhouseState
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin
import kotlin.random.Random

/**
 * Full-screen layers behind the dashboard (the web's `.fx-layer`):
 * sun for Normal, clouds + rain + lightning for Rain, rising water for Flood,
 * heat glow + embers for Fire. Everything is skipped when animations are off.
 */
@Composable
fun BackgroundEffects(state: GreenhouseState, animationsEnabled: Boolean, modifier: Modifier = Modifier) {
    val sunAlpha by animateFloatAsState(if (state == GreenhouseState.Normal) 1f else 0f, tween(1200), label = "sun")
    val cloudAlpha by animateFloatAsState(if (state == GreenhouseState.Rain) 1f else 0f, tween(1200), label = "clouds")
    val fireAlpha by animateFloatAsState(if (state == GreenhouseState.Fire) 1f else 0f, tween(1200), label = "fire")
    // 1 = water hidden below the screen, 0 = risen to its 30% line.
    val waterHidden by animateFloatAsState(
        targetValue = if (state == GreenhouseState.Flood) 0f else 1f,
        animationSpec = tween(2600, easing = CubicBezierEasing(.2f, .8f, .2f, 1f)),
        label = "water",
    )

    val loop = rememberInfiniteTransition(label = "fx")
    val sunTurn by loop.animateFloat(0f, 360f, infiniteRepeatable(tween(80_000, easing = LinearEasing)), label = "sunTurn")
    val drift by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(14_000), RepeatMode.Reverse), label = "drift")
    val heat by loop.animateFloat(.7f, 1f, infiniteRepeatable(tween(1400), RepeatMode.Reverse), label = "heat")
    val bob by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(4000, easing = LinearEasing)), label = "bob")
    val waveX by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(77_000, easing = LinearEasing)), label = "waveX")

    val flash = remember { Animatable(0f) }
    LaunchedEffect(state, animationsEnabled) {
        flash.snapTo(0f)
        if (state != GreenhouseState.Rain || !animationsEnabled) return@LaunchedEffect
        while (isActive) {
            delay(Random.nextLong(6_000, 13_000))
            flash.animateTo(0f, keyframes {
                durationMillis = 900
                0f at 0
                .5f at 72
                .08f at 144
                .35f at 234
                0f at 900
            })
        }
    }

    Box(modifier.fillMaxSize()) {
        if (animationsEnabled) {
            Canvas(Modifier.fillMaxSize()) {
                if (sunAlpha > 0f) drawSun(sunAlpha, sunTurn)
                if (cloudAlpha > 0f) drawClouds(cloudAlpha, drift)
                if (waterHidden < 1f) drawWater(waterHidden, bob, waveX)
                if (fireAlpha > 0f) drawHeat(fireAlpha * heat)
            }
            Particles(state, Modifier.fillMaxSize())
            Canvas(Modifier.fillMaxSize()) {
                if (flash.value > 0f) drawRect(Color.White.copy(alpha = flash.value))
            }
        }
    }
}

// ---------- Static layers ----------

private fun DrawScope.drawSun(alpha: Float, turn: Float) {
    val vmin = min(size.width, size.height) / 100f
    val radius = 45 * vmin
    val center = Offset(size.width - 10 * vmin, 10 * vmin)
    drawContext.canvas.saveLayer(Rect(Offset.Zero, size), Paint())
    rotate(turn, center) {
        for (i in 0 until 20) {
            drawArc(
                color = Color(0x29FFD666), // rgba(255,214,102,.16)
                startAngle = i * 18f - 90f, sweepAngle = 6f, useCenter = true,
                topLeft = center - Offset(radius * 1.5f, radius * 1.5f), size = Size(radius * 3f, radius * 3f),
                alpha = alpha,
            )
        }
    }
    drawCircle(
        Brush.radialGradient(0f to Color(0x73FFDD78), .45f to Color.Transparent, center = center, radius = radius),
        radius = radius, center = center, alpha = alpha,
    )
    // Radial mask so the rays fade out (CSS: mask radial-gradient #000 18% → transparent 68%).
    drawRect(
        Brush.radialGradient(.25f to Color.Black, .96f to Color.Transparent, center = center, radius = radius),
        blendMode = BlendMode.DstIn,
    )
    drawContext.canvas.restore()
}

private fun DrawScope.drawClouds(alpha: Float, drift: Float) {
    val dx = drift * size.width * .06f
    fun cloud(cx: Float, rx: Float, ry: Float, color: Color) {
        val center = Offset(cx + dx, 0f)
        scale(scaleX = 1f, scaleY = ry / rx, pivot = center) {
            drawCircle(
                Brush.radialGradient(0f to color, .7f to Color.Transparent, center = center, radius = rx),
                radius = rx, center = center, alpha = alpha,
            )
        }
    }
    cloud(size.width * .2f, size.width * .6f, size.height * .3f, Color(0x525A7387))
    cloud(size.width * .75f, size.width * .5f, size.height * .28f, Color(0x4750697D))
}

private fun DrawScope.drawWater(hidden: Float, bob: Float, waveX: Float) {
    val height = size.height * .3f
    val top = size.height - height + hidden * (height + 48.dp.toPx() + 24.dp.toPx())
    val crest = 24.dp.toPx()
    val wavelength = 300.dp.toPx()
    fun layer(color: Color, phase: Float, speed: Float, reverse: Boolean, extraTop: Float) {
        val lift = sin((bob + phase) * 2 * Math.PI).toFloat() * 4.dp.toPx() - 4.dp.toPx()
        val y = top + extraTop + lift
        var shift = ((waveX * speed) % 1f) * wavelength * 2
        if (reverse) shift = -shift
        val path = Path().apply {
            var x = -wavelength * 2 + (shift % (wavelength * 2))
            moveTo(x, y)
            while (x < size.width + wavelength) {
                quadraticTo(x + wavelength / 4, y - crest / 2, x + wavelength / 2, y)
                quadraticTo(x + wavelength * 3 / 4, y + crest / 2, x + wavelength, y)
                x += wavelength
            }
            lineTo(x, size.height)
            lineTo(-wavelength * 2, size.height)
            close()
        }
        drawPath(path, color)
    }
    layer(Color(0x382A8C94), phase = .375f, speed = 7f, reverse = true, extraTop = -14.dp.toPx())
    layer(Color(0x4D247887), phase = 0f, speed = 11f, reverse = false, extraTop = 0f)
}

private fun DrawScope.drawHeat(alpha: Float) {
    val bottom = Offset(size.width / 2, size.height * 1.1f)
    val rx = size.width * .9f
    val ry = size.height * .45f
    scale(1f, ry / rx, pivot = bottom) {
        drawCircle(
            Brush.radialGradient(0f to Color(0x66FF7828), .7f to Color.Transparent, center = bottom, radius = rx),
            radius = rx, center = bottom, alpha = alpha,
        )
    }
    val center = Offset(size.width / 2, size.height / 2)
    val corner = kotlin.math.hypot(size.width / 2, size.height / 2)
    drawRect(
        Brush.radialGradient(.55f to Color.Transparent, 1f to Color(0x33A01E14), center = center, radius = corner),
        alpha = alpha,
    )
}

// ---------- Particles (port of fx.js) ----------

private class Particle(
    var x: Float, var y: Float,
    var vx: Float = 0f, var vy: Float = 0f,
    var r: Float = 0f, var ph: Float = 0f, var a: Float = 1f,
    var tail: Float = 0f, var life: Float = 0f, var max: Float = 1f,
)

private fun rand(a: Float, b: Float) = a + Random.nextFloat() * (b - a)

/** Particle simulation in dp units, stepped once per frame. */
private class ParticleSystem {
    var state: GreenhouseState = GreenhouseState.Waiting
    var w = 0f
    var h = 0f
    val parts = ArrayList<Particle>()
    val splashes = ArrayList<Particle>()
    private var lastNanos = 0L

    private val baseCount
        get() = when (state) {
            GreenhouseState.Normal -> 45
            GreenhouseState.Rain -> 260
            GreenhouseState.Flood -> 70
            GreenhouseState.Fire -> 140
            GreenhouseState.Waiting -> 0
        }

    // Same density scaling as the web: count × clamp(area / 1e6, .4, 2) (CSS px ≈ dp).
    private val target get() = Math.round(baseCount * max(.4f, min(2f, (w * h) / 1e6f)))

    fun reset(newState: GreenhouseState) {
        state = newState
        parts.clear()
        splashes.clear()
        lastNanos = 0L
        if (w > 0f) repeat(target) { parts += make(init = true) }
    }

    fun resize(width: Float, height: Float) {
        if (width == w && height == h) return
        val first = w == 0f
        w = width
        h = height
        if (first) reset(state)
    }

    private fun make(init: Boolean): Particle = when (state) {
        GreenhouseState.Rain -> {
            val speed = rand(750f, 1150f)
            Particle(
                x = rand(-100f, w + 120f), y = if (init) rand(-h, h) else rand(-200f, -20f),
                vx = -speed * .18f, vy = speed, tail = rand(.014f, .024f), a = rand(.25f, .55f),
            )
        }
        GreenhouseState.Flood -> Particle(
            x = rand(0f, w), y = if (init) rand(h * (WATER_LINE + .02f), h) else h + 8f,
            vy = -rand(25f, 70f), r = rand(2f, 7f), ph = rand(0f, 6.28f),
        )
        GreenhouseState.Fire -> {
            val life = rand(2f, 5f)
            Particle(
                x = rand(0f, w), y = if (init) rand(h * .3f, h) else h + rand(0f, 30f),
                vx = rand(-20f, 20f), vy = -rand(60f, 190f), r = rand(1f, 3.6f), life = life, max = life,
            )
        }
        else -> Particle(
            x = rand(0f, w), y = if (init) rand(0f, h) else h + 10f,
            vx = rand(-8f, 8f), vy = -rand(8f, 24f), r = rand(1.2f, 3.4f),
            ph = rand(0f, 6.28f), a = rand(.25f, .6f),
        )
    }

    fun step(nanos: Long) {
        if (w == 0f || baseCount == 0) return
        val dt = if (lastNanos == 0L) 0f else min(.05f, (nanos - lastNanos) / 1e9f)
        lastNanos = nanos
        val t = nanos / 1e6f // ms, like performance.now()

        parts.removeAll { p -> !update(p, dt, t) }
        repeat(target - parts.size) { parts += make(init = false) }
        if (state == GreenhouseState.Rain) {
            splashes.removeAll { s ->
                s.vy += 900f * dt
                s.x += s.vx * dt
                s.y += s.vy * dt
                s.life -= dt
                s.life <= 0f
            }
        }
    }

    private fun update(p: Particle, dt: Float, t: Float): Boolean = when (state) {
        GreenhouseState.Rain -> {
            p.x += p.vx * dt
            p.y += p.vy * dt
            if (p.y >= h) {
                repeat(3) {
                    splashes += Particle(x = p.x, y = h - 2f, vx = rand(-90f, 90f), vy = -rand(120f, 260f), life = rand(.25f, .45f))
                }
                false
            } else true
        }
        GreenhouseState.Flood -> {
            p.x += sin(t / 450f + p.ph) * 18f * dt
            p.y += p.vy * dt
            p.y > h * WATER_LINE + p.r + 6f
        }
        GreenhouseState.Fire -> {
            p.vx += rand(-70f, 70f) * dt
            p.x += p.vx * dt
            p.y += p.vy * dt
            p.life -= dt
            p.life > 0f && p.y > -20f
        }
        else -> {
            p.x += (p.vx + sin(t / 1000f + p.ph) * 12f) * dt
            p.y += p.vy * dt
            p.y > -10f
        }
    }

    fun DrawScope.draw(t: Float) {
        when (state) {
            GreenhouseState.Rain -> {
                for (p in parts) {
                    drawLine(
                        Color(70, 120, 150).copy(alpha = p.a),
                        Offset(p.x, p.y), Offset(p.x - p.vx * p.tail, p.y - p.vy * p.tail),
                        strokeWidth = 1.3f,
                    )
                }
                for (s in splashes) drawCircle(Color(70, 120, 150).copy(alpha = min(1f, s.life * 2)), 1.4f, Offset(s.x, s.y))
            }
            GreenhouseState.Flood -> for (p in parts) {
                drawCircle(Color.White.copy(alpha = .6f), p.r, Offset(p.x, p.y), style = Stroke(1.2f))
                drawCircle(Color.White.copy(alpha = .55f), p.r * .25f, Offset(p.x - p.r * .35f, p.y - p.r * .35f))
            }
            GreenhouseState.Fire -> for (p in parts) {
                val k = p.life / p.max
                val hue = 12f + 38f * k // yellow when fresh, red as it cools
                drawCircle(Color.hsl(hue, 1f, .6f, alpha = k * .18f), p.r * 4, Offset(p.x, p.y), blendMode = BlendMode.Plus)
                drawCircle(Color.hsl(hue, 1f, (55f + 20f * k) / 100f, alpha = k), p.r, Offset(p.x, p.y), blendMode = BlendMode.Plus)
            }
            GreenhouseState.Normal -> for (p in parts) {
                val twinkle = .6f + .4f * sin(t / 400f + p.ph)
                drawCircle(Color(140, 196, 80).copy(alpha = (p.a * twinkle).coerceIn(0f, 1f)), p.r, Offset(p.x, p.y))
            }
            GreenhouseState.Waiting -> Unit
        }
    }

    companion object {
        const val WATER_LINE = .7f // flood water covers the bottom 30% of the screen
    }
}

@Composable
private fun Particles(state: GreenhouseState, modifier: Modifier) {
    val system = remember { ParticleSystem() }
    val frame = remember { mutableLongStateOf(0L) }

    LaunchedEffect(state) {
        system.reset(state)
        if (state == GreenhouseState.Waiting) return@LaunchedEffect
        while (isActive) {
            withFrameNanos { nanos ->
                system.step(nanos)
                frame.longValue = nanos
            }
        }
    }

    Canvas(modifier.graphicsLayer { compositingStrategy = CompositingStrategy.Offscreen }) {
        val nanos = frame.longValue // read here so only the draw phase re-runs each frame
        system.resize(size.width / density, size.height / density)
        scale(density, density, pivot = Offset.Zero) {
            with(system) { draw(nanos / 1e6f) }
        }
    }
}
