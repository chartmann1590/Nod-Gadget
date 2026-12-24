package io.github.chartmann1590.nod_gadget

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.util.Log

/**
 * Keeps the app alive for the gadget and shows how it is doing in a notification
 * that stays for as long as the app runs. The work is in lib/gadget.dart.
 */
class RelayService : Service() {
    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val app = application as GadgetApp
        getSystemService(NotificationManager::class.java).createNotificationChannel(
            NotificationChannel("relay", "Gadget connection", NotificationManager.IMPORTANCE_LOW).apply { setShowBadge(false) }
        )
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        // Android lets people swipe it away. It comes back, because the app is still running.
        val again = PendingIntent.getForegroundService(this, 1, Intent(this, RelayService::class.java), PendingIntent.FLAG_IMMUTABLE)
        val notification = Notification.Builder(this, "relay")
            .setSmallIcon(R.drawable.ic_notification)
            .setColor(getColor(R.color.nod))
            .setContentTitle(app.statusTitle)
            .setContentText(app.statusText)
            .setContentIntent(open)
            .setDeleteIntent(again)
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setShowWhen(false)
            .apply { if (Build.VERSION.SDK_INT >= 31) setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE) }
            .build()
        try {
            if (Build.VERSION.SDK_INT >= 29) startForeground(1, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE)
            else startForeground(1, notification)
            running = true
        } catch (e: Exception) { // Bluetooth permission was taken away
            Log.w("RelayService", "cannot run in the background", e)
            stopSelf()
            return START_NOT_STICKY
        }
        return START_STICKY
    }

    override fun onDestroy() {
        running = false
        super.onDestroy()
    }

    companion object {
        var running = false
            private set

        /** Starts it, or shows the newest status when it runs already. */
        fun start(context: Context) {
            val intent = Intent(context, RelayService::class.java)
            try {
                if (running) context.startService(intent) else context.startForegroundService(intent)
            } catch (e: Exception) { // not allowed right now; the app starts it when opened
                Log.w("RelayService", "not started", e)
            }
        }
    }
}

/** After a restart of the phone or an update of the app. */
class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val app = context.applicationContext as GadgetApp
        if (app.prefs.getBoolean("keep", false)) RelayService.start(app)
    }
}
