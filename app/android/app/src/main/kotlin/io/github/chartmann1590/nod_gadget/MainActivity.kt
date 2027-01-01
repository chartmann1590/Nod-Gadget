package io.github.chartmann1590.nod_gadget

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.view.WindowManager
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine

class MainActivity : FlutterActivity() {
    private val app get() = application as GadgetApp

    // The engine outlives this screen: it also carries the gadget's internet.
    override fun provideFlutterEngine(context: Context): FlutterEngine = app.engine

    override fun onResume() {
        super.onResume()
        app.screen = this
        keepScreenOn()
        askForNotifications()
    }

    override fun onPause() {
        app.screen = null
        super.onPause()
    }

    fun keepScreenOn() {
        val flag = WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
        if (app.screenOn) window.addFlags(flag) else window.clearFlags(flag)
    }

    /** Once a gadget is connected. Android itself stops asking after two refusals. */
    fun askForNotifications() {
        if (Build.VERSION.SDK_INT < 33 || app.askedNotifications || !app.prefs.getBoolean("keep", false)) return
        if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED) return
        app.askedNotifications = true
        requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), NOTIFICATIONS)
    }

    override fun onRequestPermissionsResult(code: Int, permissions: Array<out String>, results: IntArray) {
        super.onRequestPermissionsResult(code, permissions, results)
        if (code == NOTIFICATIONS && results.firstOrNull() == PackageManager.PERMISSION_GRANTED) RelayService.start(app)
    }

    private companion object {
        const val NOTIFICATIONS = 7301
    }
}
