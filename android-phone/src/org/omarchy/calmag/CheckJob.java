package org.omarchy.calmag;

import android.app.job.JobInfo;
import android.app.job.JobParameters;
import android.app.job.JobScheduler;
import android.app.job.JobService;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.ServiceConnection;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.Process;
import android.util.Log;

// Android starts this about every quarter of an hour, also while the app is
// closed and after a restart of the phone; when to exactly is up to Android. It
// runs in the process of CheckService, binds that for one look at the tent
// and lets the process end, so nothing of the app stays in memory.
public final class CheckJob extends JobService {
    private static final String TAG = "growtool";
    private static final int ID = 1;
    // The shortest that Android allows.
    private static final long EVERY_MS = 15 * 60 * 1000L;
    // C++ gives up after 50 seconds (TentCheck::LongestMs); this is for when it hangs.
    private static final long LONGEST_MS = 90 * 1000L;
    // The look under way. Main thread only.
    private static CheckJob running;

    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable giveUp = this::giveUp;
    private JobParameters parameters;
    private final ServiceConnection connection = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName name, IBinder binder) {}
        @Override public void onServiceDisconnected(ComponentName name) {}
    };

    // From C++ in the app: whether to look from now on. One that is planned
    // already stays, or each start of the app would put the next look off.
    // Returns whether it is so.
    public static boolean plan(Context context, boolean on) {
        JobScheduler scheduler = context.getSystemService(JobScheduler.class);
        JobInfo planned = scheduler.getPendingJob(ID);
        if (!on) {
            scheduler.cancel(ID);   // also one that runs right now
            return true;
        }
        if (planned != null && planned.isPersisted() && planned.getIntervalMillis() == EVERY_MS)
            return true;
        int result = scheduler.schedule(new JobInfo.Builder(ID, new ComponentName(context, CheckJob.class))
                .setPeriodic(EVERY_MS)
                .setRequiredNetworkType(JobInfo.NETWORK_TYPE_ANY)
                .setPersisted(true)
                .build());
        if (result != JobScheduler.RESULT_SUCCESS)
            Log.w(TAG, "the looks at the tent could not be planned");
        return result == JobScheduler.RESULT_SUCCESS;
    }

    // From C++ in this process, when the look is over; on Qt's thread.
    public static void done() {
        new Handler(Looper.getMainLooper()).post(() -> {
            if (running != null)
                running.end();
        });
    }

    @Override
    public boolean onStartJob(JobParameters job) {
        if (running != null)
            return false;
        if (!getApplicationContext().bindService(new Intent(this, CheckService.class), connection, Context.BIND_AUTO_CREATE)) {
            Log.w(TAG, "the look at the tent did not start");
            getApplicationContext().unbindService(connection);
            return false;
        }
        running = this;
        parameters = job;
        handler.postDelayed(giveUp, LONGEST_MS);
        return true;
    }

    // Android takes the time back, for one because the network is gone or no
    // notice is wanted any more. Qt's main() still runs then and must not
    // go on to send one; its files are replaced whole or not at all.
    @Override
    public boolean onStopJob(JobParameters job) {
        running = null;
        handler.removeCallbacks(giveUp);
        leave(true);
        return false;
    }

    private void end() {
        running = null;
        handler.removeCallbacks(giveUp);
        jobFinished(parameters, false);
        leave(false);
    }

    private void giveUp() {
        running = null;
        Log.w(TAG, "the look at the tent took too long");
        jobFinished(parameters, false);
        leave(true);
    }

    // The process ends at once: once Android knows the job is over it may
    // freeze the process, and the next look would find it like that. What tells
    // Android is in this thread's queue already, and this comes after it.
    private void leave(boolean kill) {
        handler.post(() -> {
            if (kill)
                Process.killProcess(Process.myPid());
            // Without its only client the service ends, and with it the
            // process (QtServiceBase.onDestroy).
            getApplicationContext().unbindService(connection);
        });
    }
}
