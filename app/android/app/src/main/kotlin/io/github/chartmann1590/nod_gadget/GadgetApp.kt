package io.github.chartmann1590.nod_gadget

import android.annotation.SuppressLint
import android.app.Application
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.PowerManager
import android.provider.Settings
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.embedding.engine.dart.DartExecutor
import io.flutter.plugin.common.EventChannel
import io.flutter.plugin.common.MethodChannel

class GadgetApp : Application() {
    lateinit var engine: FlutterEngine
        private set
    var screen: MainActivity? = null // while it is in front
    var screenOn = false // during an update
        private set
    var askedNotifications = false
    var statusTitle = "Nod Gadget"
        private set
    var statusText = "Looking for your gadget"
        private set
    val prefs by lazy { getSharedPreferences("background", Context.MODE_PRIVATE)!! }
    private val power by lazy { getSystemService(PowerManager::class.java)!! }
    private val wakeLock by lazy {
        power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "nod_gadget:relay").apply { setReferenceCounted(false) }
    }

    override fun onCreate() {
        super.onCreate()
        engine = FlutterEngine(this)
        MethodChannel(engine.dartExecutor.binaryMessenger, "nod_gadget/background").setMethodCallHandler { call, result ->
            when (call.method) {
                "keep" -> {
                    val keep = call.arguments == true
                    prefs.edit().putBoolean("keep", keep).apply()
                    if (keep) {
                        RelayService.start(this)
                        screen?.askForNotifications()
                    } else stopService(Intent(this, RelayService::class.java))
                    result.success(null)
                }
                "status" -> {
                    statusTitle = call.argument<String>("title") ?: statusTitle
                    statusText = call.argument<String>("text") ?: statusText
                    if (RelayService.running) RelayService.start(this)
                    result.success(null)
                }
                "update" -> {
                    AppUpdate.announce(this, call.arguments as String)
                    result.success(null)
                }
                "install" -> try {
                    result.success(AppUpdate.install(screen ?: this, call.arguments as String))
                } catch (e: Exception) {
                    result.error("install", e.message, null)
                }
                "screenOn" -> {
                    screenOn = call.arguments == true
                    screen?.keepScreenOn()
                    result.success(null)
                }
                "busy" -> {
                    wakeLock.acquire((call.arguments as? Int ?: 10_000).toLong())
                    result.success(null)
                }
                "unrestricted" -> result.success(power.isIgnoringBatteryOptimizations(packageName))
                "askUnrestricted" -> {
                    askUnrestricted()
                    result.success(null)
                }
                else -> result.notImplemented()
            }
        }
        EventChannel(engine.dartExecutor.binaryMessenger, "nod_gadget/heading").setStreamHandler(Compass(this))
        engine.dartExecutor.executeDartEntrypoint(DartExecutor.DartEntrypoint.createDefault())
    }

    // Allowed for apps that keep a paired device connected.
    @SuppressLint("BatteryLife")
    private fun askUnrestricted() {
        startActivity(
            Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:$packageName"))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        )
    }
}
