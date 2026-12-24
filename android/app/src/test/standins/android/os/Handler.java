package android.os;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.*;

public class Handler {
    private final List<Object[]> waiting = new ArrayList<>();
    public Handler(Looper looper) {}
    public boolean post(Runnable work) { return postDelayed(work, 0); }
    public synchronized boolean postDelayed(Runnable work, long delay) {
        Object[] entry = {work, null};
        entry[1] = Looper.QUEUE.schedule(() -> {
            synchronized (this) { if (!waiting.remove(entry)) return; }
            try { work.run(); } catch (Throwable crash) { crash.printStackTrace(); System.exit(3); }
        }, delay, TimeUnit.MILLISECONDS);
        waiting.add(entry);
        return true;
    }
    public synchronized void removeCallbacks(Runnable work) { waiting.removeIf(entry -> entry[0] == work && ((Future<?>) entry[1]).cancel(false)); }
    public synchronized void removeCallbacksAndMessages(Object token) { waiting.removeIf(entry -> ((Future<?>) entry[1]).cancel(false)); }
}
