package org.omarchy.calmag;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.os.PowerManager;
import android.provider.Settings;
import android.util.Log;

// The notices, and what Android lets the app do for them. Called from C++
// (platform_android.cpp), from the app and from the look in the background.
public final class Notices {
    // Two channels, so that each can be set apart in Android's settings.
    private static final String TENT = "tent";
    private static final String WATER = "water";

    private Notices() {}

    private static NotificationManager manager(Context context) {
        return context.getSystemService(NotificationManager.class);
    }

    // With the first channel, made while the app is on screen, Android asks
    // the user whether the app may show notices (it is built for Android 11).
    // Made again, a channel only takes over its name.
    public static void createChannels(Context context, String tent, String water) {
        manager(context).createNotificationChannel(new NotificationChannel(TENT, tent, NotificationManager.IMPORTANCE_HIGH));
        manager(context).createNotificationChannel(new NotificationChannel(WATER, water, NotificationManager.IMPORTANCE_DEFAULT));
    }

    // Not when the user has switched the channel off in Android's settings.
    // One that is not there yet has not been switched off.
    private static boolean open(Context context, String channel) {
        NotificationChannel made = manager(context).getNotificationChannel(channel);
        return made == null || made.getImportance() != NotificationManager.IMPORTANCE_NONE;
    }

    // Whether all of them get through.
    public static boolean allowed(Context context) {
        return manager(context).areNotificationsEnabled() && open(context, TENT) && open(context, WATER);
    }

    // Returns whether it went out. One with the same key takes its place. It
    // names no category: as an "alarm" it would get through "Do not disturb",
    // and that is for the user to say.
    public static boolean show(Context context, String title, String body, boolean urgent, String key) {
        String channel = urgent ? TENT : WATER;
        if (!manager(context).areNotificationsEnabled() || !open(context, channel)
                || manager(context).getNotificationChannel(channel) == null)
            return false;
        Intent app = context.getPackageManager().getLaunchIntentForPackage(context.getPackageName());
        Notification.Builder notice = new Notification.Builder(context, channel)
                .setSmallIcon(context.getResources().getIdentifier("notice", "drawable", context.getPackageName()))
                .setContentTitle(title)
                .setContentText(body)
                .setStyle(new Notification.BigTextStyle().bigText(body))
                .setAutoCancel(true);
        if (app != null)
            notice.setContentIntent(PendingIntent.getActivity(context, 0, app, PendingIntent.FLAG_IMMUTABLE));
        manager(context).notify(key, 1, notice.build());
        return true;
    }

    // Whether Android lets the looks go on while the phone lies still.
    public static boolean unrestricted(Context context) {
        return context.getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(context.getPackageName());
    }

    // Android's own question, which the user answers.
    public static void askUnrestricted(Context context) {
        open(context, new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.fromParts("package", context.getPackageName(), null)));
    }

    public static void openSettings(Context context) {
        open(context, new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, context.getPackageName()));
    }

    private static void open(Context context, Intent intent) {
        try {
            context.startActivity(intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
        } catch (ActivityNotFoundException e) {
            Log.w("growtool", "this Android has no such page");
        }
    }
}
