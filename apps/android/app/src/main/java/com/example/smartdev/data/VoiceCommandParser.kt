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
 *   "règle le seuil d'humidité à 40"             -> CFG:{"soil_min":40}
 *   "redémarre la carte" / "reset the board"     -> RESET  (reboots the ESP32)
 *
 * Returns null when nothing matches, so the caller can try the next
 * recognition candidate.
 */
object VoiceCommandParser {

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
    private val RESET_WORDS = setOf(
        "reset", "reboot", "restart", "redemarre", "redemarrer", "redemarrez",
        "reinitialise", "reinitialiser", "reinitialisez",
    )

    fun parse(spoken: String): VoiceCommand? {
        val words = normalize(spoken)
        if (words.isEmpty()) return null
        val set = words.toSet()

        // "mode auto(matique)" / "automatic mode"
        if (set.any { it == "auto" || it.startsWith("automati") }) {
            return VoiceCommand("AUTO", "Automatic mode")
        }

        // "redémarre la carte" / "reset the board" -> RESET. Not when a pump or
        // LED word is present ("restart the pump" is not a board reboot).
        if (set.any { it in RESET_WORDS } && set.none { it in PUMP_WORDS || it in LED_WORDS }) {
            return VoiceCommand("RESET", "Reset the board")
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
        return null
    }

    /** Lower case, no accents, apostrophes/hyphens/punctuation -> spaces, split in words. */
    internal fun normalize(text: String): List<String> {
        val noAccents = Normalizer.normalize(text.lowercase(), Normalizer.Form.NFD)
            .replace(Regex("\\p{Mn}+"), "")
        return noAccents.split(Regex("[^a-z0-9]+")).filter { it.isNotEmpty() }
    }
}
