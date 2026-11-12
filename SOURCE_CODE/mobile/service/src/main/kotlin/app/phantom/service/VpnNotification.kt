package app.phantom.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.net.Uri

/** The foreground notification (spec 10): server and mode, traffic, «Стоп», «Следующий сервер» in auto mode. */
class VpnNotification(private val context: Context) {
    private val manager = context.getSystemService(NotificationManager::class.java)

    init {
        manager.createNotificationChannel(
            NotificationChannel(CHANNEL_ID, context.getString(R.string.vpn_channel), NotificationManager.IMPORTANCE_LOW)
                .apply { setShowBadge(false) },
        )
    }

    fun starting(): Notification = base()
        .setContentTitle(context.getString(R.string.vpn_starting))
        .addAction(stopAction())
        .build()

    /** [serverName] can be thousands of characters long: it is cut here, the system ellipsizes the rest. */
    fun running(serverName: String?, autoModeName: String?, upBps: Long?, downBps: Long?): Notification {
        val title = serverName?.take(MAX_TITLE) ?: context.getString(R.string.vpn_server_unknown)
        val mode = autoModeName?.let { context.getString(R.string.vpn_running_auto, it.take(MAX_TITLE)) }
            ?: context.getString(R.string.vpn_running_manual)
        val text = if (upBps != null && downBps != null) {
            mode + " · " + context.getString(R.string.vpn_traffic, speed(upBps), speed(downBps))
        } else {
            mode
        }
        val builder = base().setContentTitle(title).setContentText(text).addAction(stopAction())
        if (autoModeName != null) builder.addAction(serviceAction(PhantomVpnService.ACTION_NEXT, R.string.vpn_action_next, REQUEST_NEXT))
        return builder.build()
    }

    /** Left behind when the service stops on an error, so the reason stays visible. */
    fun showFailure(message: String) = notice(FAILURE_ID, context.getString(R.string.vpn_failed), message, openApp())

    /** A separate notice while the VPN runs (auto mode events, the manual watchdog); a newer one replaces it. */
    fun alert(title: String, message: String) = notice(ALERT_ID, title, message, openApp())

    /** Same as [alert], but opens straight to that auto mode's status screen (its reject-reasons
     * table) instead of just the app — spec 6.2 "NoneQualified" is a report to look at, not just
     * a number to notice. `MainActivity` (`:app`) has no compile-time reference here, so this is
     * a `phantom://autostatus/<id>` deep link through the same `VIEW` + `scheme="phantom"`
     * intent filter the import links already use — `:app` tells the two apart by host. */
    fun alertAutoStatus(title: String, message: String, autoModeId: Long) =
        notice(ALERT_ID, title, message, openAutoStatus(autoModeId))

    private fun notice(id: Int, title: String, message: String, contentIntent: PendingIntent?) {
        val notification = Notification.Builder(context, CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_vpn_notification)
            .setContentTitle(title)
            .setContentText(message)
            .setStyle(Notification.BigTextStyle().bigText(message))
            .setContentIntent(contentIntent)
            .setAutoCancel(true)
            .build()
        manager.notify(id, notification)
    }

    fun update(notification: Notification) = manager.notify(ID, notification)

    fun clearFailure() = manager.cancel(FAILURE_ID)

    private fun base(): Notification.Builder = Notification.Builder(context, CHANNEL_ID)
        .setSmallIcon(R.drawable.ic_vpn_notification)
        .setOngoing(true)
        .setOnlyAlertOnce(true)
        .setShowWhen(false)
        .setContentIntent(openApp())

    private fun stopAction() = serviceAction(PhantomVpnService.ACTION_STOP, R.string.vpn_action_stop, REQUEST_STOP)

    private fun serviceAction(action: String, label: Int, request: Int): Notification.Action {
        val intent = Intent(context, PhantomVpnService::class.java).setAction(action)
        val pending = PendingIntent.getService(context, request, intent, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        return Notification.Action.Builder(null, context.getString(label), pending).build()
    }

    private fun openApp(): PendingIntent? {
        val launch = context.packageManager.getLaunchIntentForPackage(context.packageName) ?: return null
        return PendingIntent.getActivity(context, REQUEST_OPEN, launch, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
    }

    private fun openAutoStatus(autoModeId: Long): PendingIntent {
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse("phantom://autostatus/$autoModeId"))
            .setPackage(context.packageName)
        return PendingIntent.getActivity(context, REQUEST_OPEN_AUTO_STATUS, intent, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
    }

    private fun speed(bps: Long): String = when {
        bps < 1024 -> context.getString(R.string.vpn_speed_b, bps)
        bps < 1024 * 1024 -> context.getString(R.string.vpn_speed_kb, bps / 1024.0)
        else -> context.getString(R.string.vpn_speed_mb, bps / (1024.0 * 1024.0))
    }

    companion object {
        const val ID = 1
        private const val FAILURE_ID = 2
        private const val ALERT_ID = 3
        private const val CHANNEL_ID = "vpn"
        private const val MAX_TITLE = 80
        private const val REQUEST_STOP = 1
        private const val REQUEST_NEXT = 2
        private const val REQUEST_OPEN = 3
        private const val REQUEST_OPEN_AUTO_STATUS = 4
    }
}
