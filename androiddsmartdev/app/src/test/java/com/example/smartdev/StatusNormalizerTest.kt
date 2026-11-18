package com.example.smartdev

import com.example.smartdev.data.GreenhouseState
import com.example.smartdev.data.StatusNormalizer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class StatusNormalizerTest {

    @Test
    fun `documented ESP32 payload is normalized`() {
        val s = StatusNormalizer.normalize(
            mapOf(
                "temp" to 24.5, "hum" to 55, "soil_temp" to 21.8, "soil_hum" to 42, "battery" to 87,
                "light" to 620, "pressure" to 1013.2, "co2" to 480, "wind_speed" to 3.2, "uptime" to 120,
                "rain" to false, "flood" to false, "fire" to false, "state" to "normal",
            ),
            now = 1000L,
        )
        assertEquals(24.5, s.airTemperature!!, 0.0)
        assertEquals(55.0, s.airHumidity!!, 0.0)
        assertEquals(21.8, s.soilTemperature!!, 0.0)
        assertEquals(42.0, s.soilHumidity!!, 0.0)
        assertEquals(1013.2, s.pressure!!, 0.0)
        assertEquals(3.2, s.windSpeed!!, 0.0)
        assertEquals(GreenhouseState.Normal, s.state)
        assertFalse(s.rain)
        assertEquals(1000L, s.lastUpdate)
    }

    @Test
    fun `aliases, string numbers and string booleans are accepted`() {
        val s = StatusNormalizer.normalize(mapOf("temperature" to "19.5", "moisture" to "", "raining" to "detected"))
        assertEquals(19.5, s.airTemperature!!, 0.0)
        assertNull(s.soilHumidity)
        assertTrue(s.rain)
        assertEquals(GreenhouseState.Rain, s.state)
    }

    @Test
    fun `state is derived from sensors when not reported`() {
        assertEquals(GreenhouseState.Fire, StatusNormalizer.normalize(mapOf("smoke" to 150, "rain" to true)).state)
        assertEquals(GreenhouseState.Flood, StatusNormalizer.normalize(mapOf("water_level" to 80)).state)
        assertEquals(GreenhouseState.Rain, StatusNormalizer.normalize(mapOf("rain_mm" to 0.4)).state)
        assertEquals(GreenhouseState.Normal, StatusNormalizer.normalize(mapOf("temp" to 20)).state)
    }

    @Test
    fun `reported state wins and unknown values fall back to normal`() {
        assertEquals(GreenhouseState.Flood, StatusNormalizer.normalize(mapOf("state" to " FLOOD ", "fire" to true)).state)
        assertEquals(GreenhouseState.Normal, StatusNormalizer.normalize(mapOf("status" to "storm", "fire" to true)).state)
    }
}
