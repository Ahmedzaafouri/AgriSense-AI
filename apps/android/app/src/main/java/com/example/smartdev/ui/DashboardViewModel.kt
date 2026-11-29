package com.example.smartdev.ui

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.example.smartdev.data.DashboardData
import com.example.smartdev.data.GreenhouseRepository
import com.example.smartdev.data.VoiceCommandParser
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch

class DashboardViewModel : ViewModel() {
    private val repository = GreenhouseRepository(viewModelScope)

    val data: StateFlow<DashboardData> = repository.data

    private val _voiceFeedback = MutableStateFlow<VoiceFeedback?>(null)
    /** Result of the last voice command, shown under the microphone button. */
    val voiceFeedback: StateFlow<VoiceFeedback?> = _voiceFeedback.asStateFlow()

    /**
     * Speech recognition candidates (best first): the first one that matches a
     * known order is published to the ESP32.
     */
    fun onSpeechResults(candidates: List<String>) {
        val heard = candidates.firstOrNull().orEmpty()
        val (text, command) = candidates.firstNotNullOfOrNull { c -> VoiceCommandParser.parse(c)?.let { c to it } }
            ?: run {
                _voiceFeedback.value = VoiceFeedback(heard, null, sent = false)
                return
            }
        viewModelScope.launch {
            val sent = repository.publishCommand(command.mqtt)
            _voiceFeedback.value = VoiceFeedback(text, command.description, sent)
        }
    }

    fun onSpeechUnavailable() {
        _voiceFeedback.value = VoiceFeedback("", null, sent = false, unavailable = true)
    }

    init {
        repository.start()
    }

    override fun onCleared() {
        repository.stop()
    }
}

/** What the user said, the order it became (null = not understood) and whether it reached the broker. */
data class VoiceFeedback(
    val heard: String,
    val order: String?,
    val sent: Boolean,
    val unavailable: Boolean = false,
)
