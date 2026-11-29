package com.example.smartdev.data

/**
 * Broker settings: the same defaults as apps/web-dashboard/.env.example
 * (see docs/mqtt-protocol.md). Change the topic prefix on both the ESP32 and here.
 */
object MqttConfig {
    const val HOST = "broker.emqx.io"
    const val PORT = 1883
    const val USERNAME = "web"
    const val PASSWORD = "web1234"
    const val TELEMETRY_TOPIC = "elbahi-sd7x9/device/status"
    const val COMMAND_TOPIC = "elbahi-sd7x9/device/cmd" // voice commands -> ESP32
    const val QOS = 1
    const val KEEP_ALIVE_SECONDS = 60
    const val RECONNECT_DELAY_MS = 3_000L
    const val HISTORY_SIZE = 100

    val serverUri: String get() = "tcp://$HOST:$PORT"
}
