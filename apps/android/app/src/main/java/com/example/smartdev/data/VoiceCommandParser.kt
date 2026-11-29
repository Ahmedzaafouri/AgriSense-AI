package com.example.smartdev.data

import java.text.Normalizer

/** One spoken order translated to the ESP32 MQTT command (same set as the web dashboard). */
data class VoiceCommand(val mqtt: String, val description: String)

/**
 * Turns a phrase from Android speech recognition (French or English) into a
 * command for elbahi-sd7x9/device/cmd. Examples:
 *
 *   "allume la pompe" / "turn on the pump"     -> PUMP_ON
 *   "arrête l'irrigation"                       -> PUMP_OFF
 *   "allume la LED" / "turn on the light"      -> LED_ON
 *   "éteins la lumière"                          -> LED_OFF
 *   "mode automatique"                           -> AUTO
 *   "analyse l'image feu"                        -> AI:fire.jpg
 *   "règle le seuil d'humidité à 40"             -> CFG:{"soil_min":40}
 *   "état de la serre" / "status"                -> TELEMETRY
 *
 * Returns null when nothing matches, so the caller can try the next
 * recognition candidate.
 */
object VoiceCommandParser {

    private val SCENE_WORDS = mapOf(
        "feu" to "fire", "incendie" to "fire", "fire" to "fire",
        "inondation" to "flood", "crue" to "flood", "flood" to "flood",
        "pluie" to "rain", "rain" to "rain",
        "normal" to "normal", "normale" to "normal",
    )

    private val OFF_WORDS = setOf(
        "eteins", "eteint", "eteindre", "eteignez", "arrete", "arreter", "arretez", "stop", "stoppe",
        "coupe", "couper", "desactive", "desactiver", "off",
    )
    private val ON_WORDS = setOf(
        "allume", "allumer", "allumez", "demarre", "demarrer", "active", "activer", "lance", "lancer",
        "marche", "start", "on", "arrose", "arroser", "water",
    )
    private val PUMP_WORDS = setOf("pompe", "pump", "irrigation", "arrose", "arroser", "arrosage", "water", "watering")
    private val LED_WORDS = setOf("led", "leds", "lumiere", "lampe", "light")
    private val AI_WORDS = setOf("analyse", "analyser", "analyze", "image", "photo", "classe", "detecte", "ia", "ai")
    private val STATUS_WORDS = setOf("etat", "status", "mesures", "mesure", "readings", "point", "resume", "telemetrie", "telemetry")

    fun parse(spoken: String): VoiceCommand? {
        val words = normalize(spoken)
        if (words.isEmpty()) return null
        val set = words.toSet()

        // "mode auto(matique)" / "automatic mode"
        if (set.any { it == "auto" || it.startsWith("automati") }) {
            return VoiceCommand("AUTO", "Automatic mode")
        }

        // "analyse l'image feu" -> AI:fire.jpg
        val scene = words.firstNotNullOfOrNull { SCENE_WORDS[it] }
        if (scene != null && set.any { it in AI_WORDS }) {
            return VoiceCommand("AI:$scene.jpg", "AI on $scene.jpg")
        }

        // "seuil d'humidité à 40" -> CFG:{"soil_min":40}
        if (set.any { it == "seuil" || it == "threshold" }) {
            val value = words.firstNotNullOfOrNull { it.toIntOrNull() } ?: return null
            if (value !in 0..100) return null
            return VoiceCommand("CFG:{\"soil_min\":$value}", "Soil threshold $value %")
        }

        val off = set.any { it in OFF_WORDS }
        val on = set.any { it in ON_WORDS }

        // Pump before LED: "arrose" alone means pump on, "arrête d'arroser" pump off
        if (set.any { it in PUMP_WORDS }) {
            return when {
                off -> VoiceCommand("PUMP_OFF", "Pump OFF")
                on -> VoiceCommand("PUMP_ON", "Pump ON")
                else -> null
            }
        }

        if (set.any { it in LED_WORDS }) {
            return when {
                off -> VoiceCommand("LED_OFF", "LED OFF")
                on -> VoiceCommand("LED_ON", "LED ON")
                else -> null
            }
        }

        if (set.any { it in STATUS_WORDS }) {
            return VoiceCommand("TELEMETRY", "Telemetry request")
        }
        return null
    }

    /** Lower case, no accents, apostrophes/hyphens/punctuation -> spaces, split in words. */
    internal fun normalize(text: String): List<String> {
        val noAccents = Normalizer.normalize(text.lowercase(), Normalizer.Form.NFD)
            .replace(Regex("\\p{Mn}+"), "")
        return noAccents.split(Regex("[^a-z0-9]+")).filter { it.isNotEmpty() }
    }
}
