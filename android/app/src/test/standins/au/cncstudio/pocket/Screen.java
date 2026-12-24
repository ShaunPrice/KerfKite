package au.cncstudio.pocket;

import android.app.Activity;
import android.app.AlertDialog;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;

/** One screen of Pocket for its check, its views found by what they say. */
class Screen {
    static int checks;
    final Activity activity;

    Screen(Activity activity) throws Exception {
        this.activity = activity;
        AlertDialog.SHOWN.clear();
        Looper.run(() -> { activity.open(); return null; });
    }

    static void check(boolean holds, String what) {
        checks++;
        if (!holds) throw new AssertionError(what);
    }
    static void until(Callable<Boolean> holds, long milliseconds, String what) throws Exception {
        long end = System.nanoTime() + milliseconds * 1000000;
        while (!Looper.run(holds)) {
            if (System.nanoTime() > end) throw new AssertionError(what);
            Thread.sleep(10);
        }
        checks++;
    }
    static <T extends View> List<T> find(View from, Class<T> kind) {
        List<T> all = new ArrayList<>();
        find(from, kind, all);
        return all;
    }
    private static <T extends View> void find(View from, Class<T> kind, List<T> into) {
        if (kind.isInstance(from)) into.add(kind.cast(from));
        if (from instanceof ViewGroup) for (View child : ((ViewGroup) from).children) find(child, kind, into);
    }
    boolean says(String text) {
        for (TextView view : find(activity.content, TextView.class))
            if (view.getVisibility() == View.VISIBLE && view.getText().toString().contains(text)) return true;
        return false;
    }
    static Button button(View in, String label) {
        for (Button view : find(in, Button.class)) if (view.getText().toString().equals(label)) return view;
        throw new AssertionError("no button " + label);
    }
    Button button(String label) { return button(activity.content, label); }
    boolean tap(String label) throws Exception { return Looper.run(() -> button(label).tap()); }
    static AlertDialog dialog() { return AlertDialog.SHOWN.get(AlertDialog.SHOWN.size() - 1); }
    void leave() throws Exception { Looper.run(() -> { activity.leave(); return null; }); }

    interface Check { void run() throws Exception; }
    /** Runs every check, says which do not hold, and ends the program. */
    static void run(String what, Check... all) throws Exception {
        boolean passed = true;
        for (Check one : all)
            try { one.run(); } catch (AssertionError | RuntimeException failed) { passed = false; System.out.println("FAILED " + failed); }
        if (passed) System.out.println("PASS " + checks + " " + what);
        System.exit(passed ? 0 : 1);
    }
}
