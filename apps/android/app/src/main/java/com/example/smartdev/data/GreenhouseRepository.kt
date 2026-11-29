package com.example.smartdev.data

import android.util.Log
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.eclipse.paho.client.mqttv3.IMqttDeliveryToken
import org.eclipse.paho.client.mqttv3.MqttCallback
import org.eclipse.paho.client.mqttv3.MqttClient
import org.eclipse.paho.client.mqttv3.MqttConnectOptions
import org.eclipse.paho.client.mqttv3.MqttMessage
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence
import org.json.JSONObject

enum class ConnectionState { Connecting, Connected, Disconnected }

/** Everything the dashboard screen shows (what the server sent over /api/events). */
data class DashboardData(
    val connection: ConnectionState = ConnectionState.Connecting,
    val status: GreenhouseStatus = GreenhouseStatus(),
    val history: List<GreenhouseStatus> = emptyList(),
)

/**
 * Subscribes directly to the broker, replacing the Node.js server: the phone
 * connects to MQTT itself, normalizes each message and keeps the last 100.
 */
class GreenhouseRepository(private val scope: CoroutineScope) {

    private val _data = MutableStateFlow(DashboardData())
    val data: StateFlow<DashboardData> = _data.asStateFlow()

    private var job: Job? = null

    /** Client of the current session, used to publish commands (null while disconnected). */
    @Volatile
    private var activeClient: MqttClient? = null

    fun start() {
        if (job?.isActive == true) return
        job = scope.launch(Dispatchers.IO) {
            while (isActive) {
                runSession()
                _data.update { it.copy(connection = ConnectionState.Disconnected) }
                delay(MqttConfig.RECONNECT_DELAY_MS)
            }
        }
    }

    /**
     * Publishes one text command (PUMP_ON, LED_OFF, AUTO, ...) on the ESP32 command
     * topic with QoS 1. Returns false when not connected or the publish fails.
     */
    suspend fun publishCommand(command: String): Boolean = withContext(Dispatchers.IO) {
        val client = activeClient
        if (client == null || !client.isConnected) return@withContext false
        runCatching {
            client.publish(MqttConfig.COMMAND_TOPIC, MqttMessage(command.toByteArray(Charsets.UTF_8)).apply { qos = MqttConfig.QOS })
        }.onFailure { Log.e(TAG, "Publishing '$command' failed", it) }.isSuccess
    }

    fun stop() {
        job?.cancel()
        job = null
        _data.update { it.copy(connection = ConnectionState.Disconnected) }
    }

    /** One connection lifetime: connect, subscribe, then wait until it drops. */
    private suspend fun runSession() {
        val clientId = "agrisense-android-${System.currentTimeMillis()}"
        val client = MqttClient(MqttConfig.serverUri, clientId, MemoryPersistence())
        val lost = CompletableDeferred<Unit>()
        try {
            client.setCallback(object : MqttCallback {
                override fun connectionLost(cause: Throwable?) {
                    Log.w(TAG, "MQTT connection lost: ${cause?.message}")
                    lost.complete(Unit)
                }

                override fun messageArrived(topic: String, message: MqttMessage) {
                    handleMessage(String(message.payload, Charsets.UTF_8))
                }

                override fun deliveryComplete(token: IMqttDeliveryToken?) = Unit
            })

            val options = MqttConnectOptions().apply {
                userName = MqttConfig.USERNAME
                password = MqttConfig.PASSWORD.toCharArray()
                mqttVersion = MqttConnectOptions.MQTT_VERSION_3_1_1
                isCleanSession = true
                keepAliveInterval = MqttConfig.KEEP_ALIVE_SECONDS
                connectionTimeout = 10
                isAutomaticReconnect = false // reconnection is handled by start()'s loop
            }
            client.connect(options)
            client.subscribe(MqttConfig.TELEMETRY_TOPIC, MqttConfig.QOS)
            Log.i(TAG, "Connected to MQTT and subscribed to ${MqttConfig.TELEMETRY_TOPIC}")
            activeClient = client
            _data.update { it.copy(connection = ConnectionState.Connected) }

            lost.await()
        } catch (e: Exception) {
            if (e !is kotlinx.coroutines.CancellationException) {
                Log.e(TAG, "MQTT error (retrying in ${MqttConfig.RECONNECT_DELAY_MS} ms)", e)
            } else {
                throw e
            }
        } finally {
            withContext(NonCancellable) {
                activeClient = null
                runCatching { if (client.isConnected) client.disconnectForcibly(500, 500) }
                runCatching { client.close(true) }
            }
        }
    }

    private fun handleMessage(text: String) {
        val payload = try {
            JSONObject(text).toMap()
        } catch (e: Exception) {
            Log.e(TAG, "Invalid MQTT JSON: ${e.message}")
            return
        }
        val status = StatusNormalizer.normalize(payload)
        _data.update { current ->
            DashboardData(
                connection = ConnectionState.Connected,
                status = status,
                history = (current.history + status).takeLast(MqttConfig.HISTORY_SIZE),
            )
        }
    }

    private fun JSONObject.toMap(): Map<String, Any?> =
        keys().asSequence().associateWith { key -> opt(key).takeUnless { it == JSONObject.NULL } }

    private companion object {
        const val TAG = "AgriSenseMqtt"
    }
}
