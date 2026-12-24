package org.pal4.port;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;
import android.widget.Toast;

/** The installer can kill the old process before delivering its success callback. */
public final class AndroidUpdateRestart extends BroadcastReceiver {
    private static final long WINDOW_MS = 30 * 60 * 1000L;
    private static final String CHANNEL = "pal4_updates";
    private static final int UPDATE_NOTICE = 4101;

    static boolean needsNotificationPermission(Context context) {
        return Build.VERSION.SDK_INT >= 33 && context.checkSelfPermission(
            Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED;
    }

    static void dismissNotice(Context context) {
        context.getSystemService(NotificationManager.class).cancel(UPDATE_NOTICE);
    }

    private static void offerReturn(Context context, Intent launch) {
        // Do not alert after a successful automatic return or a manual launch.
        if (!completed(context)) return;
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        if (!needsNotificationPermission(context) && manager.areNotificationsEnabled()) {
            manager.createNotificationChannel(
                new NotificationChannel(CHANNEL, "程序更新", NotificationManager.IMPORTANCE_HIGH));
            NotificationChannel channel = manager.getNotificationChannel(CHANNEL);
            if (channel != null && channel.getImportance() != NotificationManager.IMPORTANCE_NONE) {
                PendingIntent open = PendingIntent.getActivity(context, UPDATE_NOTICE, launch,
                    PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
                Notification notice = new Notification.Builder(context, CHANNEL)
                    .setSmallIcon(android.R.drawable.stat_sys_download_done)
                    .setContentTitle("更新完成，点击打开")
                    .setContentText("PAL4 已更新至 " + BuildConfig.VERSION_NAME)
                    .setContentIntent(open).setAutoCancel(true).setTimeoutAfter(24 * 60 * 60_000L)
                    .build();
                manager.notify(UPDATE_NOTICE, notice);
                return;
            }
        }
        // Older launchers couldn't request notification permission before upgrading.
        Toast.makeText(context, "更新完成，请从桌面打开 PAL4。", Toast.LENGTH_LONG).show();
    }

    private static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences("pal4_update_commit", Context.MODE_PRIVATE);
    }

    static boolean remember(Context context, int session, int target, String token) {
        // This must survive replacement. Only arm it for a verified, user-requested APK.
        return target > BuildConfig.VERSION_CODE && prefs(context).edit().clear()
            .putInt("session", session).putInt("target", target).putString("token", token)
            .putLong("started", System.currentTimeMillis()).commit();
    }

    static void clear(Context context) {
        prefs(context).edit().clear().apply();
    }

    static boolean matches(long started, long now, int target, int installed) {
        return started > 0 && now >= started && now - started <= WINDOW_MS
            && target > 0 && target == installed;
    }

    static boolean completed(Context context) {
        SharedPreferences p = prefs(context);
        return matches(p.getLong("started", 0), System.currentTimeMillis(),
            p.getInt("target", -1), BuildConfig.VERSION_CODE);
    }

    static boolean ownsCallback(Context context, int session, String token) {
        SharedPreferences p = prefs(context);
        return session >= 0 && session == p.getInt("session", -1)
            && token != null && token.equals(p.getString("token", null))
            && p.getInt("target", -1) > BuildConfig.VERSION_CODE;
    }

    @Override public void onReceive(Context context, Intent intent) {
        if (!Intent.ACTION_MY_PACKAGE_REPLACED.equals(intent.getAction()) || !completed(context)) return;
        // The launcher consumes the marker, including when the installer callback won the race.
        // Normal store/ADB installs must never bring the game to the foreground.
        Intent launch = Intent.makeMainActivity(new ComponentName(context, AndroidLauncherActivity.class))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        try { context.startActivity(launch); }
        catch (RuntimeException restricted) {
            Log.w("PAL4", "Open the updated launcher from the home screen", restricted);
        }
        // A background start can be silently refused. Check the launcher receipt
        // rather than treating startActivity() returning normally as success.
        PendingResult pending = goAsync();
        Context app = context.getApplicationContext();
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            try { offerReturn(app, launch); }
            catch (RuntimeException e) { Log.w("PAL4", "Update notification unavailable", e); }
            finally { pending.finish(); }
        }, 1500);
    }
}
