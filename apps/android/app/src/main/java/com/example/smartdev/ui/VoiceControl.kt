package com.example.smartdev.ui

import android.app.Activity
import android.content.ActivityNotFoundException
import android.content.Intent
import android.speech.RecognizerIntent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.example.smartdev.ui.theme.Card
import com.example.smartdev.ui.theme.Danger
import com.example.smartdev.ui.theme.Green
import com.example.smartdev.ui.theme.Ink
import com.example.smartdev.ui.theme.Muted
import com.example.smartdev.ui.theme.Surface

/**
 * Voice control card: the microphone uses Android speech recognition and sends
 * the recognised order straight to the ESP32 over MQTT.
 */
@Composable
fun VoiceControlPanel(
    feedback: VoiceFeedback?,
    connected: Boolean,
    accent: Color,
    line: Color,
    onSpeechResults: (List<String>) -> Unit,
    onSpeechUnavailable: () -> Unit,
) {
    var french by rememberSaveable { mutableStateOf(true) }

    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
        if (result.resultCode == Activity.RESULT_OK) {
            val candidates = result.data?.getStringArrayListExtra(RecognizerIntent.EXTRA_RESULTS).orEmpty()
            if (candidates.isNotEmpty()) onSpeechResults(candidates)
        }
    }

    fun listen() {
        val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
            putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            putExtra(RecognizerIntent.EXTRA_LANGUAGE, if (french) "fr-FR" else "en-US")
            putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 5)
            putExtra(
                RecognizerIntent.EXTRA_PROMPT,
                if (french) "Ex. : « allume la pompe », « éteins la LED »" else "e.g. \"turn on the pump\", \"turn off the LED\"",
            )
        }
        try {
            launcher.launch(intent)
        } catch (_: ActivityNotFoundException) {
            onSpeechUnavailable()
        }
    }

    val shape = RoundedCornerShape(15.dp)
    Column(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(Card)
            .border(1.dp, line, shape)
            .padding(20.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(
                    "VOICE CONTROL", color = Muted, fontSize = 12.5.sp,
                    fontWeight = FontWeight.ExtraBold, letterSpacing = 1.5.sp,
                )
                Text(
                    "Speak to your greenhouse",
                    color = Ink, fontSize = 19.sp, fontWeight = FontWeight.Bold,
                    modifier = Modifier.padding(top = 5.dp),
                )
            }
            Pill(if (french) "FR" else "EN", Modifier.semantics { contentDescription = "Speech language" }) {
                french = !french
            }
        }
        Text(
            if (french) "« allume la pompe », « éteins la LED », « mode automatique », " +
                "« analyse l'image feu », « seuil d'humidité à 40 », « état de la serre »"
            else "\"turn on the pump\", \"turn off the LED\", \"automatic mode\", " +
                "\"analyze the fire image\", \"soil threshold 40\", \"status\"",
            color = Muted, fontSize = 13.sp, lineHeight = 18.sp,
            modifier = Modifier.padding(top = 8.dp, bottom = 14.dp),
        )
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
            MicButton(accent, enabled = connected, onClick = ::listen)
            Column(Modifier.weight(1f)) {
                FeedbackText(feedback, connected)
            }
        }
    }
}

@Composable
private fun FeedbackText(feedback: VoiceFeedback?, connected: Boolean) {
    val (title, detail, color) = when {
        !connected -> Triple("Waiting for MQTT", "Voice orders need the broker connection.", Muted)
        feedback == null -> Triple("Tap the microphone", "Your order is sent to the ESP32.", Muted)
        feedback.unavailable -> Triple("No speech recognition", "Install or enable Google voice typing.", Danger)
        feedback.order == null -> Triple("Not understood", "“${feedback.heard}”", Danger)
        !feedback.sent -> Triple("${feedback.order}: not sent", "MQTT is not connected.", Danger)
        else -> Triple("${feedback.order} ✓", "“${feedback.heard}”", Green)
    }
    Text(title, color = if (color == Muted) Ink else color, fontSize = 15.sp, fontWeight = FontWeight.Bold)
    Text(detail, color = Muted, fontSize = 13.sp, modifier = Modifier.padding(top = 2.dp))
}

@Composable
private fun MicButton(accent: Color, enabled: Boolean, onClick: () -> Unit) {
    val bg = if (enabled) accent else Color(0xFFC9D3CC)
    Box(
        Modifier
            .size(58.dp)
            .clip(CircleShape)
            .background(bg)
            .clickable(enabled = enabled, onClick = onClick)
            .semantics { contentDescription = "Voice command" },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.size(26.dp)) {
            val w = size.width
            val stroke = w * 0.09f
            // capsule
            drawRoundRect(
                Color.White,
                topLeft = Offset(w * 0.34f, 0f),
                size = Size(w * 0.32f, w * 0.62f),
                cornerRadius = CornerRadius(w * 0.16f),
            )
            // cradle
            drawArc(
                Color.White, startAngle = 0f, sweepAngle = 180f, useCenter = false,
                topLeft = Offset(w * 0.2f, w * 0.18f), size = Size(w * 0.6f, w * 0.6f),
                style = Stroke(stroke, cap = StrokeCap.Round),
            )
            // stem + base
            drawLine(Color.White, Offset(w / 2, w * 0.78f), Offset(w / 2, w * 0.95f), stroke, StrokeCap.Round)
            drawLine(Color.White, Offset(w * 0.34f, w * 0.95f), Offset(w * 0.66f, w * 0.95f), stroke, StrokeCap.Round)
        }
    }
}

@Composable
private fun Pill(text: String, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Text(
        text,
        color = Ink, fontSize = 13.sp, fontWeight = FontWeight.Bold,
        modifier = modifier
            .clip(CircleShape)
            .background(Surface)
            .border(1.dp, Color(0xFFDCE6DE), CircleShape)
            .clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 8.dp),
    )
}
