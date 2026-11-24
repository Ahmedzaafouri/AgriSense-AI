package com.example.smartdev.data

/** Greenhouse condition reported by the ESP32 (mirrors the web dashboard's states). */
enum class GreenhouseState(val label: String) {
    Waiting("Waiting"),
    Normal("Normal"),
    Rain("Rain"),
    Flood("Flood"),
    Fire("Fire"),
}

/** Normalized telemetry, the same shape the web server keeps in `status`. */
data class GreenhouseStatus(
    val airTemperature: Double? = null,
    val airHumidity: Double? = null,
    val soilTemperature: Double? = null,
    val soilHumidity: Double? = null,
    val rain: Boolean = false,
    val flood: Boolean = false,
    val fire: Boolean = false,
    val state: GreenhouseState = GreenhouseState.Waiting,
    val battery: Double? = null,
    val light: Double? = null,
    val pressure: Double? = null,
    val co2: Double? = null,
    val windSpeed: Double? = null,
    val uptime: Double? = null,
    val pumpOn: Boolean? = null,
    val relayOn: Boolean? = null,
    val led: String? = null,
    /** Epoch millis of the last received message, or null before the first one. */
    val lastUpdate: Long? = null,
)

/**
 * Port of `normalize()` from apps/web-dashboard/server.js: accepts the several field
 * aliases the ESP32 firmware may use and derives the alert flags and state.
 */
object StatusNormalizer {

    fun normalize(payload: Map<String, Any?>, now: Long = System.currentTimeMillis()): GreenhouseStatus {
        val rain = booleanFrom(payload, "rain", "raining", "rain_detected")
        val flood = booleanFrom(payload, "flood", "flooding", "flood_detected", "water_flood")
        val fire = booleanFrom(payload, "fire", "flame", "fire_detected")
        val rainValue = numberFrom(payload, "rain_mm", "rainfall")
        val floodLevel = numberFrom(payload, "water_level", "flood_level", "waterLevel")
        val smoke = numberFrom(payload, "smoke", "smoke_ppm")

        val isRain = rain == true || (rainValue != null && rainValue > 0)
        val isFlood = flood == true || (floodLevel != null && floodLevel >= 80)
        val isFire = fire == true || (smoke != null && smoke > 100)

        return GreenhouseStatus(
            airTemperature = numberFrom(payload, "temp", "temperature", "air_temperature", "airTemp"),
            airHumidity = numberFrom(payload, "hum", "humidity", "air_humidity", "airHum"),
            soilTemperature = numberFrom(payload, "soil_temp", "soilTemperature", "earth_temp"),
            soilHumidity = numberFrom(payload, "soil_hum", "soilHumidity", "earth_hum", "soil_pct", "moisture"),
            rain = isRain,
            flood = isFlood,
            fire = isFire,
            state = determineState(payload, isRain, isFlood, isFire),
            battery = numberFrom(payload, "battery", "battery_pct", "batteryPercent", "voltage"),
            light = numberFrom(payload, "light", "light_lux", "lux", "illumination"),
            pressure = numberFrom(payload, "pressure", "pressure_hpa"),
            co2 = numberFrom(payload, "co2", "co2_ppm"),
            windSpeed = numberFrom(payload, "wind", "wind_speed", "windSpeed"),
            uptime = numberFrom(payload, "uptime", "uptime_seconds"),
            pumpOn = booleanFrom(payload, "pump", "pump_on", "irrigation"),
            relayOn = booleanFrom(payload, "relay", "relay_on"),
            led = truthyString(payload["led"]) ?: truthyString(payload["led_state"]),
            lastUpdate = now,
        )
    }

    private fun determineState(
        payload: Map<String, Any?>,
        rain: Boolean,
        flood: Boolean,
        fire: Boolean,
    ): GreenhouseState {
        val reported = truthyString(payload["state"]) ?: truthyString(payload["status"])
        if (reported != null) {
            return when (reported.trim().lowercase()) {
                "fire" -> GreenhouseState.Fire
                "flood" -> GreenhouseState.Flood
                "rain" -> GreenhouseState.Rain
                else -> GreenhouseState.Normal
            }
        }
        return when {
            fire -> GreenhouseState.Fire
            flood -> GreenhouseState.Flood
            rain -> GreenhouseState.Rain
            else -> GreenhouseState.Normal
        }
    }

    private fun numberFrom(payload: Map<String, Any?>, vararg names: String): Double? {
        for (name in names) {
            val raw = payload[name] ?: continue
            val value = when (raw) {
                is Number -> raw.toDouble()
                is Boolean -> if (raw) 1.0 else 0.0
                is String -> if (raw.isBlank()) continue else raw.trim().toDoubleOrNull()
                else -> null
            }
            if (value != null && value.isFinite()) return value
        }
        return null
    }

    private fun booleanFrom(payload: Map<String, Any?>, vararg names: String): Boolean? {
        for (name in names) {
            val raw = payload[name] ?: continue
            if (raw is Boolean) return raw
            when (raw.toString().lowercase()) {
                "1", "true", "on", "yes", "detected" -> return true
                "0", "false", "off", "no", "clear" -> return false
            }
        }
        return null
    }

    /** JS-style `value || null` for strings: empty, false and 0 count as missing. */
    private fun truthyString(value: Any?): String? = when (value) {
        null, false -> null
        is Number -> if (value.toDouble() == 0.0) null else value.toString()
        else -> value.toString().takeIf { it.isNotEmpty() }
    }
}
