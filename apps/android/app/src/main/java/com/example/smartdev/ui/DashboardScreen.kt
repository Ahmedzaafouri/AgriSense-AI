package com.example.smartdev.ui

import android.provider.Settings
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.CubicBezierEasing
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.keyframes
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.lerp
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.example.smartdev.data.ConnectionState
import com.example.smartdev.data.DashboardData
import com.example.smartdev.data.GreenhouseState
import com.example.smartdev.data.GreenhouseStatus
import com.example.smartdev.ui.theme.Amber
import com.example.smartdev.ui.theme.Card
import com.example.smartdev.ui.theme.Danger
import com.example.smartdev.ui.theme.Green
import com.example.smartdev.ui.theme.Ink
import com.example.smartdev.ui.theme.Muted
import com.example.smartdev.ui.theme.StatePalette
import com.example.smartdev.ui.theme.Surface
import com.example.smartdev.ui.theme.paletteFor
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.graphics.drawscope.Stroke
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.text.DateFormat
import java.util.Date
import java.util.Locale
import kotlin.math.cos
import kotlin.math.sin

private val EaseOutCubic = CubicBezierEasing(.33f, 1f, .68f, 1f)
private val Rise = CubicBezierEasing(.2f, .8f, .2f, 1f)
private val Pop = CubicBezierEasing(.2f, 1.6f, .4f, 1f)

private val LabelStyle = TextStyle(
    color = Muted, fontSize = 12.5.sp, fontWeight = FontWeight.ExtraBold, letterSpacing = 1.5.sp,
)

private data class MetricSpec(
    val label: String,
    val unit: String,
    val digits: Int,
    val primary: Boolean = false,
    val value: (GreenhouseStatus) -> Double?,
)

private val Metrics = listOf(
    MetricSpec("Air temperature", "°C", 1, primary = true) { it.airTemperature },
    MetricSpec("Air humidity", "%", 1, primary = true) { it.airHumidity },
    MetricSpec("Earth temperature", "°C", 1) { it.soilTemperature },
    MetricSpec("Earth humidity", "%", 1) { it.soilHumidity },
    MetricSpec("Battery", "%", 1) { it.battery },
    MetricSpec("Light level", "lux", 0) { it.light },
    MetricSpec("Pressure", "hPa", 1) { it.pressure },
    MetricSpec("CO₂", "ppm", 0) { it.co2 },
    MetricSpec("Wind speed", "km/h", 1) { it.windSpeed },
    MetricSpec("Device uptime", "s", 0) { it.uptime },
)

@Composable
fun DashboardScreen(viewModel: DashboardViewModel) {
    val data by viewModel.data.collectAsStateWithLifecycle()
    val voiceFeedback by viewModel.voiceFeedback.collectAsStateWithLifecycle()
    val context = LocalContext.current
    // Android's "Remove animations" setting plays the role of prefers-reduced-motion.
    val animationsEnabled = remember {
        Settings.Global.getFloat(context.contentResolver, Settings.Global.ANIMATOR_DURATION_SCALE, 1f) != 0f
    }
    DashboardContent(
        data, animationsEnabled,
        voicePanel = { accent, line ->
            VoiceControlPanel(
                feedback = voiceFeedback,
                connected = data.connection == ConnectionState.Connected,
                accent = accent,
                line = line,
                onSpeechResults = viewModel::onSpeechResults,
                onSpeechUnavailable = viewModel::onSpeechUnavailable,
            )
        },
    )
}

@Composable
fun DashboardContent(
    data: DashboardData,
    animationsEnabled: Boolean,
    voicePanel: (@Composable (accent: Color, line: Color) -> Unit)? = null,
) {
    val state = data.status.state
    val palette = paletteFor(state)
    val background by animateColorAsState(palette.background, tween(1000), label = "bg")
    val accent by animateColorAsState(palette.accent, tween(800), label = "accent")
    val line by animateColorAsState(palette.line, tween(800), label = "line")
    val animated = palette.copy(accent = accent, line = line)

    Box(
        Modifier
            .fillMaxSize()
            .background(background)
            .background(
                Brush.radialGradient(
                    0f to Color(0x1F79BD43), 1f to Color.Transparent,
                    center = Offset(Float.POSITIVE_INFINITY, 0f), radius = 1100f,
                ),
            ),
    ) {
        BackgroundEffects(state, animationsEnabled)

        BoxWithConstraints(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) {
            val wide = maxWidth >= 600.dp
            val columns = when {
                maxWidth >= 900.dp -> 5
                wide -> 3
                else -> 2
            }
            Column(
                Modifier
                    .widthIn(max = 1180.dp)
                    .fillMaxWidth()
                    .verticalScroll(rememberScrollState())
                    .systemBarsPadding()
                    .padding(horizontal = if (wide) 28.dp else 16.dp, vertical = if (wide) 38.dp else 24.dp),
            ) {
                Header(data.connection, accent)
                Spacer(Modifier.height(24.dp))
                StatusBanner(data.status, wide, animationsEnabled)
                Spacer(Modifier.height(18.dp))
                if (voicePanel != null) {
                    voicePanel(accent, line)
                    Spacer(Modifier.height(18.dp))
                }
                MetricsGrid(data.status, columns, wide, animated, state, animationsEnabled)
                Spacer(Modifier.height(18.dp))
                HistoryPanel(data, animated)
            }
        }
    }
}

// ---------- Header ----------

@Composable
private fun Header(connection: ConnectionState, accent: Color) {
    Row(verticalAlignment = Alignment.Top) {
        Column(Modifier.weight(1f)) {
            Text("SMART GREENHOUSE", style = LabelStyle)
            Text(
                buildAnnotatedString {
                    append("AgriSense ")
                    withStyle(SpanStyle(color = accent)) { append("Control Center") }
                },
                color = Ink, fontSize = 27.sp, lineHeight = 32.sp, fontWeight = FontWeight.Bold,
                modifier = Modifier.padding(top = 4.dp),
            )
        }
        Spacer(Modifier.width(12.dp))
        ConnectionPill(connection)
    }
}

@Composable
private fun ConnectionPill(connection: ConnectionState) {
    val (dot, text) = when (connection) {
        ConnectionState.Connecting -> Amber to "Connecting"
        ConnectionState.Connected -> Green to "MQTT connected"
        ConnectionState.Disconnected -> Danger to "MQTT disconnected"
    }
    Row(
        Modifier
            .clip(CircleShape)
            .background(Surface)
            .border(1.dp, Color(0xFFDCE6DE), CircleShape)
            .padding(horizontal = 14.dp, vertical = 9.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Box(
            Modifier
                .size(9.dp)
                .drawBehind {
                    if (connection == ConnectionState.Connected) {
                        drawCircle(Green.copy(alpha = .12f), radius = size.minDimension / 2 + 4.dp.toPx())
                    }
                    drawCircle(dot)
                },
        )
        Text(text, color = Ink, fontSize = 13.sp, fontWeight = FontWeight.Bold)
    }
}

// ---------- Status banner ----------

@Composable
private fun StatusBanner(status: GreenhouseStatus, wide: Boolean, animate: Boolean) {
    val state = status.state
    val palette = paletteFor(state)
    val start by animateColorAsState(palette.bannerStart, tween(800), label = "bannerStart")
    val end by animateColorAsState(palette.bannerEnd, tween(800), label = "bannerEnd")

    val loop = rememberInfiniteTransition(label = "banner")
    val rainY by loop.animateFloat(-24f, 24f, infiniteRepeatable(tween(700, easing = LinearEasing)), label = "rain")
    val waveA by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(2200, easing = LinearEasing)), label = "waveA")
    val waveB by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(3000, easing = LinearEasing)), label = "waveB")
    val pulse by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(if (state == GreenhouseState.Fire) 625 else 1500), RepeatMode.Reverse), label = "pulse")
    val flicker by loop.animateFloat(0f, 1f, infiniteRepeatable(tween(750), RepeatMode.Reverse), label = "flicker")

    val glow = when {
        !animate -> 0f
        state == GreenhouseState.Normal || state == GreenhouseState.Fire -> pulse
        else -> 0f
    }
    val shadowColor = if (state == GreenhouseState.Fire) Color(0xFFD75B3A) else Color(0xFF27503A)
    val shape = RoundedCornerShape(18.dp)

    Box(
        Modifier
            .fillMaxWidth()
            .shadow((12 + 8 * glow).dp, shape, ambientColor = shadowColor, spotColor = shadowColor)
            .clip(shape)
            .background(Brush.linearGradient(listOf(start, end)))
            .drawBehind {
                if (!animate) return@drawBehind
                when (state) {
                    GreenhouseState.Rain -> drawBannerRain(rainY.dp.toPx())
                    GreenhouseState.Flood -> drawBannerFlood(waveA, waveB)
                    GreenhouseState.Fire -> drawBannerFire(flicker)
                    else -> Unit
                }
            }
            .heightIn(min = 112.dp)
            .padding(horizontal = 28.dp, vertical = 24.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        if (wide) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                StateHeading(state, animate, Modifier.weight(1f))
                Badges(status)
            }
        } else {
            Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
                StateHeading(state, animate)
                Badges(status)
            }
        }
    }
}

@Composable
private fun StateHeading(state: GreenhouseState, animate: Boolean, modifier: Modifier = Modifier) {
    // "pop" the label in whenever the state changes (not on first display).
    val pop = remember { Animatable(1f) }
    val previous = remember { mutableListOf(state) }
    LaunchedEffect(state) {
        if (previous[0] != state) {
            previous[0] = state
            if (animate) {
                pop.snapTo(0f)
                pop.animateTo(1f, tween(700, easing = Pop))
            }
        }
    }

    Row(modifier, verticalAlignment = Alignment.CenterVertically) {
        if (state != GreenhouseState.Waiting) {
            StateIcon(state, animate, Modifier.size(58.dp))
            Spacer(Modifier.width(18.dp))
        }
        Column {
            Text("CURRENT CONDITION", style = LabelStyle.copy(color = Color.White.copy(alpha = .72f)))
            Text(
                state.label,
                color = Color.White, fontSize = 32.sp, fontWeight = FontWeight.Bold,
                modifier = Modifier
                    .padding(top = 7.dp)
                    .graphicsLayer {
                        val p = pop.value
                        scaleX = .6f + .4f * p
                        scaleY = .6f + .4f * p
                        alpha = p.coerceIn(0f, 1f)
                    },
            )
        }
    }
}

@Composable
private fun Badges(status: GreenhouseStatus) {
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Badge(if (status.rain) "Rain detected" else "No rain", status.rain)
        Badge(if (status.fire) "Fire alert" else "Fire clear", status.fire)
    }
}

@Composable
private fun Badge(text: String, alert: Boolean) {
    Text(
        text,
        color = if (alert) Danger else Color.White,
        fontSize = 12.5.sp,
        fontWeight = FontWeight.ExtraBold,
        modifier = Modifier
            .clip(CircleShape)
            .background(if (alert) Color.White else Color.White.copy(alpha = .1f))
            .border(1.dp, Color.White.copy(alpha = .24f), CircleShape)
            .padding(horizontal = 12.dp, vertical = 8.dp),
    )
}

private fun DrawScope.drawBannerRain(offsetY: Float) {
    // Diagonal streaks at 105°, like the repeating-linear-gradient in styles.css.
    val color = Color(0xE6D2EBFF).copy(alpha = .38f * .9f)
    val spacing = 32.dp.toPx()
    rotate(15f) {
        var x = -size.height * 2
        while (x < size.width + size.height * 2) {
            drawLine(
                color,
                Offset(x, -size.height + offsetY), Offset(x, size.height * 2 + offsetY),
                strokeWidth = 2.dp.toPx(),
            )
            x += spacing
        }
    }
}

private fun DrawScope.drawBannerFlood(a: Float, b: Float) {
    fun wave(t: Float, height: Dp, bottom: Dp, color: Color, reverse: Boolean) {
        val phase = (if (reverse) 1 - t else t) * 2 * Math.PI
        val dx = sin(phase).toFloat() * size.width * .02f
        val dy = (1 - cos(phase).toFloat()) / 2 * -8.dp.toPx()
        val sy = 1f + .09f * (1 - cos(phase).toFloat()) - .1f
        val h = height.toPx() * sy
        val w = size.width * 1.2f
        drawOval(
            color,
            topLeft = Offset(-size.width * .1f + dx, size.height + bottom.toPx() - h + dy),
            size = Size(w, h),
        )
    }
    wave(a, 72.dp, 28.dp, Color(0x6BBFECEF), reverse = false)
    wave(b, 68.dp, 38.dp, Color(0x47DFF9F8), reverse = true)
}

private fun DrawScope.drawBannerFire(flicker: Float) {
    val w = 180.dp.toPx() * (.9f + .22f * flicker)
    val h = 90.dp.toPx() * (.9f + .22f * flicker)
    val cx = size.width * .95f - 90.dp.toPx()
    val top = size.height - 35.dp.toPx() - h / 2 + (3 - 8 * flicker).dp.toPx()
    val alpha = .75f + .25f * flicker
    listOf(
        Triple(.2f, Color(0xBFFFDC61), .18f),
        Triple(.48f, Color(0xE6FF8F34), .28f),
        Triple(.78f, Color(0xB3FFCD49), .21f),
    ).forEach { (fx, color, r) ->
        val center = Offset(cx - w / 2 + w * fx, top + h * .7f)
        val radius = kotlin.math.hypot(w, h) * r
        drawCircle(Brush.radialGradient(listOf(color, Color.Transparent), center, radius), radius, center, alpha = alpha)
    }
}

// ---------- Metric cards ----------

@Composable
private fun MetricsGrid(
    status: GreenhouseStatus,
    columns: Int,
    wide: Boolean,
    palette: StatePalette,
    state: GreenhouseState,
    animate: Boolean,
) {
    val loop = rememberInfiniteTransition(label = "cards")
    val floatT = loop.animateFloat(0f, 1f, infiniteRepeatable(tween(4000, easing = LinearEasing)), label = "float")
    val burnT = loop.animateFloat(0f, 1f, infiniteRepeatable(tween(2400, easing = LinearEasing)), label = "burn")

    Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Metrics.withIndex().chunked(columns).forEach { row ->
            Row(Modifier.height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                row.forEach { (index, spec) ->
                    MetricCard(
                        spec = spec,
                        value = spec.value(status),
                        index = index,
                        minHeight = if (wide) 132.dp else 118.dp,
                        palette = palette,
                        state = state,
                        animate = animate,
                        floatT = { floatT.value },
                        burnT = { burnT.value },
                        modifier = Modifier.weight(1f).fillMaxHeight(),
                    )
                }
                repeat(columns - row.size) { Spacer(Modifier.weight(1f)) }
            }
        }
    }
}

@Composable
private fun MetricCard(
    spec: MetricSpec,
    value: Double?,
    index: Int,
    minHeight: Dp,
    palette: StatePalette,
    state: GreenhouseState,
    animate: Boolean,
    floatT: () -> Float,
    burnT: () -> Float,
    modifier: Modifier = Modifier,
) {
    // Count up/down to the new value and "bump" the number when it changes.
    val shown = remember { Animatable(0f) }
    val bump = remember { Animatable(0f) }
    val hasShown = remember { mutableListOf(false) }
    LaunchedEffect(value) {
        if (value == null) {
            hasShown[0] = false
            return@LaunchedEffect
        }
        val target = value.toFloat()
        if (!hasShown[0] || !animate || shown.value == target) {
            hasShown[0] = true
            shown.snapTo(target)
            return@LaunchedEffect
        }
        bump.snapTo(0f)
        coroutineScope {
            launch {
                bump.animateTo(0f, keyframes { durationMillis = 600; 0f at 0; 1f at 240; 0f at 600 })
            }
            shown.animateTo(target, tween(700, easing = EaseOutCubic))
        }
    }

    val entrance = remember { Animatable(if (animate) 0f else 1f) }
    LaunchedEffect(Unit) {
        if (animate) {
            delay(index * 50L)
            entrance.animateTo(1f, tween(600, easing = Rise))
        }
    }

    val burnColor = Color(0x8CDC6942)
    val shape = RoundedCornerShape(15.dp)
    val background = if (spec.primary) {
        Brush.linearGradient(listOf(Color(0xEBFFFFFF), Color(0xD6F8FBF7)))
    } else {
        Brush.linearGradient(listOf(Card, Card))
    }

    Column(
        modifier
            .heightIn(min = minHeight)
            .graphicsLayer {
                val e = entrance.value
                alpha = e
                var ty = (1 - e) * 16.dp.toPx()
                if (animate && state == GreenhouseState.Flood) {
                    val t = ((floatT() + index * .1f) % 1f) * 2 * Math.PI
                    val k = (1 - cos(t).toFloat()) / 2
                    ty += -6.dp.toPx() * k
                    rotationZ = -.4f * k
                }
                translationY = ty
            }
            .clip(shape)
            .background(background)
            .drawBehind {
                // Border, glowing orange in Fire (the `burn` keyframes).
                var border = palette.line
                if (animate && state == GreenhouseState.Fire) {
                    val t = (burnT() + index * .0625f) % 1f
                    val k = if (t < .5f) t * 2 else 2 - t * 2
                    border = lerp(palette.line, burnColor, k)
                }
                val stroke = 1.dp.toPx()
                drawRoundRect(
                    border,
                    topLeft = Offset(stroke / 2, stroke / 2),
                    size = Size(size.width - stroke, size.height - stroke),
                    cornerRadius = CornerRadius(15.dp.toPx()),
                    style = Stroke(stroke),
                )
            }
            .padding(19.dp),
    ) {
        Text(spec.label.uppercase(Locale.ROOT), style = LabelStyle, lineHeight = 16.sp)
        Row(Modifier.padding(top = 15.dp), verticalAlignment = Alignment.Bottom) {
            val b = bump.value
            Text(
                if (value == null) "--" else String.format(Locale.US, "%.${spec.digits}f", shown.value),
                color = lerp(Ink, palette.accent, b),
                fontSize = 32.sp,
                lineHeight = 32.sp,
                fontWeight = FontWeight.Bold,
                style = TextStyle(fontFeatureSettings = "tnum"),
                modifier = Modifier.graphicsLayer {
                    scaleX = 1 + .08f * b
                    scaleY = 1 + .08f * b
                },
            )
            Spacer(Modifier.width(5.dp))
            Text(spec.unit, color = Muted, fontWeight = FontWeight.ExtraBold, modifier = Modifier.padding(bottom = 2.dp))
        }
        if (spec.primary && value == null) {
            Text("Waiting for sensor data", color = Muted, fontSize = 13.sp, modifier = Modifier.padding(top = 12.dp))
        }
    }
}

// ---------- History panel ----------

@Composable
private fun HistoryPanel(data: DashboardData, palette: StatePalette) {
    val chartColor = when (data.status.state) {
        GreenhouseState.Rain -> Color(0xFF4F87A6)
        GreenhouseState.Flood -> Color(0xFF2A8C94)
        GreenhouseState.Fire -> Color(0xFFDC6942)
        else -> Green
    }
    val lastUpdate = data.status.lastUpdate?.let {
        "Updated " + DateFormat.getTimeInstance(DateFormat.MEDIUM).format(Date(it))
    } ?: "No updates"
    val shape = RoundedCornerShape(15.dp)

    Column(
        Modifier
            .fillMaxWidth()
            .heightIn(min = 260.dp)
            .clip(shape)
            .background(Card)
            .border(1.dp, palette.line, shape)
            .padding(20.dp),
    ) {
        Row(verticalAlignment = Alignment.Top) {
            Column(Modifier.weight(1f)) {
                Text("TELEMETRY", style = LabelStyle)
                Text(
                    "Temperature history",
                    color = Ink, fontSize = 19.sp, fontWeight = FontWeight.Bold,
                    modifier = Modifier.padding(top = 5.dp, bottom = 16.dp),
                )
            }
            Text(lastUpdate, color = Muted, fontSize = 12.5.sp)
        }
        HistoryChart(
            history = data.history,
            color = chartColor,
            gridColor = Color(0xFFDCE6DE),
            modifier = Modifier.fillMaxWidth().height(190.dp),
        )
    }
}
