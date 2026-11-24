package com.example.smartdev.ui

import androidx.compose.foundation.Canvas
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.dp
import com.example.smartdev.data.GreenhouseStatus

/** Air-temperature line chart over the last 100 readings (port of drawChart()). */
@Composable
fun HistoryChart(history: List<GreenhouseStatus>, color: Color, gridColor: Color, modifier: Modifier = Modifier) {
    val values = history.mapNotNull { it.airTemperature?.toFloat() }

    Canvas(modifier) {
        val w = size.width
        val h = size.height
        for (i in 1 until 4) {
            val y = h * i / 4
            drawLine(gridColor, Offset(0f, y), Offset(w, y), strokeWidth = 1.dp.toPx())
        }
        if (values.size < 2) return@Canvas

        val min = values.min() - 2
        val max = values.max() + 2
        val range = (max - min).takeIf { it != 0f } ?: 1f
        val inset = 8.dp.toPx()
        val points = values.mapIndexed { index, value ->
            Offset(index * w / (values.size - 1), h - ((value - min) / range) * (h - 2 * inset) - inset)
        }

        val line = Path().apply {
            points.forEachIndexed { i, p -> if (i == 0) moveTo(p.x, p.y) else lineTo(p.x, p.y) }
        }
        val area = Path().apply {
            addPath(line)
            lineTo(w, h)
            lineTo(0f, h)
            close()
        }
        drawPath(area, Brush.verticalGradient(listOf(color.copy(alpha = .33f), color.copy(alpha = 0f)), 0f, h))
        drawPath(line, color, style = Stroke(width = 3.dp.toPx(), join = StrokeJoin.Round))

        val last = points.last()
        drawCircle(color, 5.dp.toPx(), Offset(last.x - 4.dp.toPx(), last.y))
    }
}
