package io.github.chartmann1590.nod_gadget

import android.content.Context
import android.hardware.GeomagneticField
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import io.flutter.plugin.common.EventChannel
import kotlin.math.atan2

/** Which way the phone points, in degrees from north. With a place, from the map's north. */
class Compass(context: Context) : EventChannel.StreamHandler, SensorEventListener {
    private val sensors = context.getSystemService(SensorManager::class.java)
    private val sensor = sensors.getDefaultSensor(Sensor.TYPE_ROTATION_VECTOR)
        ?: sensors.getDefaultSensor(Sensor.TYPE_GEOMAGNETIC_ROTATION_VECTOR)
    private val turn = FloatArray(9)
    private var correction = 0f
    private var sink: EventChannel.EventSink? = null

    override fun onListen(arguments: Any?, events: EventChannel.EventSink) {
        if (sensor == null) return events.error("compass", "This phone has no compass", null)
        val place = arguments as? List<*>
        correction = if (place == null) 0f else GeomagneticField(
            (place[0] as Double).toFloat(), (place[1] as Double).toFloat(), 0f, System.currentTimeMillis()
        ).declination
        sink = events
        sensors.registerListener(this, sensor, SensorManager.SENSOR_DELAY_UI)
    }

    override fun onCancel(arguments: Any?) {
        sink = null
        sensors.unregisterListener(this)
    }

    override fun onSensorChanged(event: SensorEvent) {
        // Some phones send more than four numbers, which older Android refuses.
        SensorManager.getRotationMatrixFromVector(turn, event.values.copyOf(minOf(event.values.size, 4)))
        // The top edge when it lies flat, the back when it is held up, or both.
        val east = turn[1] - turn[2]
        val north = turn[4] - turn[5]
        val degrees = Math.toDegrees(atan2(east, north).toDouble()) + correction
        sink?.success((degrees + 360) % 360)
    }

    override fun onAccuracyChanged(sensor: Sensor, accuracy: Int) {}
}
