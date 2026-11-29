package com.example.smartdev

import com.example.smartdev.data.VoiceCommandParser
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class VoiceCommandParserTest {

    private fun cmd(text: String) = VoiceCommandParser.parse(text)?.mqtt

    @Test
    fun `pump orders in French and English`() {
        assertEquals("PUMP_ON", cmd("Allume la pompe"))
        assertEquals("PUMP_ON", cmd("démarre l'irrigation"))
        assertEquals("PUMP_ON", cmd("arrose les plantes"))
        assertEquals("PUMP_OFF", cmd("Éteins la pompe"))
        assertEquals("PUMP_OFF", cmd("arrête d'arroser"))
        assertEquals("PUMP_ON", cmd("turn on the pump"))
        assertEquals("PUMP_OFF", cmd("stop the pump"))
    }

    @Test
    fun `led on and off`() {
        assertEquals("LED_ON", cmd("allume la LED"))
        assertEquals("LED_ON", cmd("turn on the light"))
        assertEquals("LED_OFF", cmd("éteins la lumière"))
        assertEquals("LED_OFF", cmd("switch the led off"))
        assertNull(cmd("la LED"))
    }

    @Test
    fun `auto, ai, threshold and status`() {
        assertEquals("AUTO", cmd("passe en mode automatique"))
        assertEquals("AUTO", cmd("auto mode"))
        assertEquals("AI:fire.jpg", cmd("analyse l'image incendie"))
        assertEquals("AI:flood.jpg", cmd("analyze the flood image"))
        assertEquals("CFG:{\"soil_min\":40}", cmd("règle le seuil d'humidité à 40 %"))
        assertNull(cmd("seuil 150"))
        assertEquals("TELEMETRY", cmd("quel est l'état de la serre"))
    }

    @Test
    fun `only commands the unchanged firmware understands`() {
        val net = java.io.File("../../../firmware/main/net_mqtt.c")
        if (!net.exists()) return // only checked from a full checkout
        val firmware = net.readText()
        val phrases = listOf(
            "allume la pompe", "éteins la pompe", "allume la LED", "éteins la LED", "mode automatique",
            "analyse l'image feu", "seuil d'humidité à 40", "état de la serre",
        )
        for (p in phrases) {
            val mqtt = VoiceCommandParser.parse(p)!!.mqtt
            val keyword = mqtt.substringBefore(':').let { if (':' in mqtt) "$it:" else it }
            assert(firmware.contains("\"$keyword\"")) { "net_mqtt.c does not handle $keyword" }
        }
    }

    @Test
    fun `unrelated speech is ignored`() {
        assertNull(cmd(""))
        assertNull(cmd("bonjour comment ça va"))
        assertNull(cmd("la pompe"))
    }

}
