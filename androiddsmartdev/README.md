# Run the Android App

## Requirements

- Android Studio
- Android SDK 36
- An Android phone or emulator

## Open and run

1. Open Android Studio.
2. Choose **Open** and select `androiddsmartdev`.
3. Wait for Gradle synchronization.
4. Enable an Internet connection on the emulator or phone.
5. Select an emulator or connected device.
6. Click **Run**.

The app uses:

- MQTT host: `broker.emqx.io`
- MQTT port: `1883`
- Telemetry topic: `elbahi-sd7x9/device/status`

If Gradle reports an SDK issue, open **Tools > SDK Manager** and install
**Android SDK Platform 36** and the required Build Tools.
