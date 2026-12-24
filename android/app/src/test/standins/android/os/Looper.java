package android.os;

import java.util.concurrent.*;

/** The main thread, on which everything a check does to an activity runs, as Android's does. */
public class Looper {
    static final ScheduledThreadPoolExecutor QUEUE = new ScheduledThreadPoolExecutor(1, work -> {
        Thread thread = new Thread(work, "main looper");
        thread.setDaemon(true);
        return thread;
    });
    static { QUEUE.setRemoveOnCancelPolicy(true); }
    private static final Looper MAIN = new Looper();
    public static Looper getMainLooper() { return MAIN; }

    /** Runs on the main thread and waits for it. */
    public static <T> T run(Callable<T> work) throws Exception { return QUEUE.submit(work).get(20, TimeUnit.SECONDS); }
}
