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

        Screen() throws Exception { Looper.run(() -> { activity.open(); return null; }); }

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

    /** The warning that a Stop got no answer stays until something is done about it. */
    private static void stopWarningStays() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.end();
            screen.tap("Stop");
            until(() -> screen.says("may not have stopped"), 5000, "a Stop that could not be sent is reported");
            Thread.sleep(1500);
            check(Looper.run(() -> screen.says("may not have stopped")), "the next status request took the warning away");
            screen.leave();
        }
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.refusal = 401;
            Looper.run(() -> { screen.button("Stop").tap(); return null; });
            until(() -> screen.says("Unpaired"), 3000, "a pairing that ended");
            check(Looper.run(() -> screen.says("may not have stopped")), "the end of the pairing took the warning away");
            screen.leave();
        }
        // Someone who leaves the screen before the answer is told when they come back.
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("Stop");
            Looper.run(() -> { screen.activity.pause(); return null; });
            Thread.sleep(3500);
            receiver.silent = false;
            receiver.state = "Run";
            receiver.active = true;
            Looper.run(() -> { screen.activity.resume(); return null; });
            until(() -> screen.says("Machine · Run"), 3000, "the status after coming back");
            check(Looper.run(() -> screen.says("may not have stopped")), "a Stop that failed while the screen was left was not told");
            screen.leave();
        }
        // The answer to a Stop sent while the status was out of date stays too.
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.refusal = 500;
            until(() -> screen.says("Status unavailable"), 5000, "a status that fails");
            receiver.refusal = 0;
            screen.tap("Stop");
            until(() -> screen.says("Machine · Idle"), 3000, "the status after the Stop");
            check(Looper.run(() -> screen.says("Receiver acknowledged stop.")), "the acknowledgement was cleared at once");
            screen.leave();
        }
    }

    /** A status that is out of date is not shown as if it were live. */
    private static void oldStatusIsNotShown() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("X +");
            until(() -> screen.says("timed out"), 5000, "a jog without an answer");
            Thread.sleep(1000);
            check(!Looper.run(() -> screen.says("Machine · Idle")), "a status older than its limit was shown as live");
            screen.leave();
        }
        try (Receiver receiver = new Receiver()) {
            Screen screen = new Screen();
            screen.pair(receiver);
            receiver.silent = true;
            Looper.run(() -> { screen.activity.pause(); screen.activity.resume(); return null; });
            check(!Looper.run(() -> screen.says("Machine · Idle")), "the status from before the app was left was shown as live");
            screen.leave();
        }
    }

    private interface Check { void run() throws Exception; }
    public static void main(String[] args) throws Exception {
        boolean passed = true;
        for (Check one : new Check[]{PendantActivityCheck::stopAgainAfterNoAnswer, PendantActivityCheck::stopWhileLeaving,
                PendantActivityCheck::stopWarningStays, PendantActivityCheck::oldStatusIsNotShown})
            try { one.run(); } catch (AssertionError failed) { passed = false; System.out.println("FAILED " + failed.getMessage()); }
        if (passed) System.out.println("PASS " + checks + " pendant screen checks");
        System.exit(passed ? 0 : 1);
    }
}
