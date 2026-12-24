package au.cncstudio.pocket;

import android.app.AlertDialog;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;

/**
 * Runs the pendant screen itself against a receiver on the loopback interface, with stand-ins for the parts of
 * Android it uses. Run by validation/pocket_logic_check.py.
 */
public final class PendantActivityCheck {
    private static int checks;

    private static void check(boolean holds, String what) {
        checks++;
        if (!holds) throw new AssertionError(what);
    }
    private static void until(Callable<Boolean> holds, long milliseconds, String what) throws Exception {
        long end = System.nanoTime() + milliseconds * 1000000;
        while (!Looper.run(holds)) {
            if (System.nanoTime() > end) throw new AssertionError(what);
            Thread.sleep(10);
        }
        checks++;
    }

    /** One pendant screen, its views found by what they say. */
    private static final class Screen {
        PendantActivity activity = new PendantActivity();

        Screen() throws Exception { Looper.run(() -> { activity.open(null); return null; }); }

        private static <T extends View> void find(View from, Class<T> kind, List<T> into) {
            if (kind.isInstance(from)) into.add(kind.cast(from));
            if (from instanceof ViewGroup) for (View child : ((ViewGroup) from).children) find(child, kind, into);
        }
        List<TextView> texts() {
            List<TextView> all = new ArrayList<>();
            find(activity.content, TextView.class, all);
            return all;
        }
        boolean says(String text) {
            for (TextView view : texts()) if (view.getVisibility() == View.VISIBLE && view.getText().toString().contains(text)) return true;
            return false;
        }
        Button button(String label) {
            for (TextView view : texts()) if (view instanceof Button && view.getText().toString().equals(label)) return (Button) view;
            throw new AssertionError("no button " + label);
        }
        boolean tap(String label) throws Exception { return Looper.run(() -> button(label).tap()); }

        void pair(Receiver receiver) throws Exception {
            Looper.run(() -> {
                for (TextView view : texts()) if (view instanceof EditText) view.setText(receiver.link());
                button("Pair").tap();
                AlertDialog.SHOWN.get(AlertDialog.SHOWN.size() - 1).getButton(-1).tap();
                return null;
            });
            until(() -> says("Machine · Idle") && button("X +").isEnabled(), 3000, "pairing");
        }
        void leave() throws Exception { Looper.run(() -> { activity.leave(); return null; }); }
    }

    /** A Stop that got no answer can be tapped again at once, and goes out at once. */
    private static void stopAgainAfterNoAnswer() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.silent = true;
            check(screen.tap("Stop"), "Stop is offered");
            until(() -> screen.says("may not have stopped"), 5000, "a Stop without an answer is reported");
            Thread.sleep(200);
            check(screen.tap("Stop"), "Stop is offered again");
            until(() -> receiver.actions.size() == 2, 1000, "the second Stop waited behind the status request");
            screen.leave();
        }
    }

    /** A Stop tapped just before the screen locks, the app is left or the phone rings is still sent. */
    private static void stopWhileLeaving() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("Stop");
            until(() -> receiver.actions.size() == 1, 1000, "the first Stop");
            Looper.run(() -> { screen.button("Stop").tap(); screen.activity.leave(); return null; });
            until(() -> receiver.actions.size() == 2, 1500, "a Stop was dropped because the screen was left");
        }
    }

    private interface Check { void run() throws Exception; }
    public static void main(String[] args) throws Exception {
        boolean passed = true;
        for (Check one : new Check[]{PendantActivityCheck::stopAgainAfterNoAnswer, PendantActivityCheck::stopWhileLeaving})
            try { one.run(); } catch (AssertionError failed) { passed = false; System.out.println("FAILED " + failed.getMessage()); }
        if (passed) System.out.println("PASS " + checks + " pendant screen checks");
        System.exit(passed ? 0 : 1);
    }
}
