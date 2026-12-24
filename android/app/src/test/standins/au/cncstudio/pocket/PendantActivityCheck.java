package au.cncstudio.pocket;

import android.os.Looper;
import android.widget.EditText;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.security.KeyStore;
import javax.net.ssl.KeyManagerFactory;
import javax.net.ssl.SSLContext;

/**
 * Runs the pendant screen itself against a receiver on the loopback interface, with stand-ins for the parts of
 * Android it uses. Run by validation/pocket_logic_check.py.
 */
public final class PendantActivityCheck {
    private static final class Pendant extends Screen {
        Pendant() throws Exception { super(new PendantActivity()); }

        void pair(Receiver receiver) throws Exception {
            Looper.run(() -> {
                find(activity.content, EditText.class).get(0).setText(receiver.link());
                button("Pair").tap();
                dialog().getButton(-1).tap();
                return null;
            });
            until(() -> says("Machine · Idle") && button("X +").isEnabled(), 15000, "pairing");
        }
    }

    /** A Stop that got no answer can be tapped again at once, and goes out at once. */
    private static void stopAgainAfterNoAnswer() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.silent = true;
            Screen.check(screen.tap("Stop"), "Stop is offered");
            Screen.until(() -> screen.says("may not have stopped"), 9000, "a Stop without an answer is reported");
            Thread.sleep(200);
            Screen.check(screen.tap("Stop"), "Stop is offered again");
            Screen.until(() -> receiver.actions.size() == 2, 2500, "the second Stop waited behind the status request");
            screen.leave();
        }
    }

    /** A Stop tapped just before the screen locks, the app is left or the phone rings is still sent. */
    private static void stopWhileLeaving() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("Stop");
            Screen.until(() -> receiver.actions.size() == 1, 5000, "the first Stop");
            Looper.run(() -> { screen.button("Stop").tap(); screen.activity.leave(); return null; });
            Screen.until(() -> receiver.actions.size() == 2, 9000, "a Stop was dropped because the screen was left");
        }
    }

    /** The warning that a Stop got no answer stays until something is done about it. */
    private static void stopWarningStays() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.end();
            screen.tap("Stop");
            Screen.until(() -> screen.says("may not have stopped"), 9000, "a Stop that could not be sent is reported");
            Thread.sleep(1500);
            Screen.check(Looper.run(() -> screen.says("may not have stopped")), "the next status request took the warning away");
            screen.leave();
        }
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.refusal = 401;
            Looper.run(() -> { screen.button("Stop").tap(); return null; });
            Screen.until(() -> screen.says("Unpaired"), 9000, "a pairing that ended");
            Screen.check(Looper.run(() -> screen.says("may not have stopped")), "the end of the pairing took the warning away");
            screen.leave();
        }
        // Someone who leaves the screen before the answer is told when they come back.
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("Stop");
            Looper.run(() -> { screen.activity.pause(); return null; });
            Thread.sleep(3500);
            receiver.silent = false;
            receiver.state = "Run";
            receiver.active = true;
            Looper.run(() -> { screen.activity.resume(); return null; });
            Screen.until(() -> screen.says("Machine · Run"), 9000, "the status after coming back");
            Screen.check(Looper.run(() -> screen.says("may not have stopped")), "a Stop that failed while the screen was left was not told");
            screen.leave();
        }
        // The answer to a Stop sent while the status was out of date stays too.
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.refusal = 500;
            Screen.until(() -> screen.says("Status unavailable"), 9000, "a status that fails");
            receiver.refusal = 0;
            screen.tap("Stop");
            Screen.until(() -> screen.says("Machine · Idle"), 9000, "the status after the Stop");
            Screen.check(Looper.run(() -> screen.says("Receiver acknowledged stop.")), "the acknowledgement was cleared at once");
            screen.leave();
        }
    }

    /** A status that is out of date is not shown as if it were live. */
    private static void oldStatusIsNotShown() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.silent = true;
            screen.tap("X +");
            Screen.until(() -> screen.says("timed out"), 9000, "a jog without an answer");
            Thread.sleep(1000);
            Screen.check(!Looper.run(() -> screen.says("Machine · Idle")), "a status older than its limit was shown as live");
            screen.leave();
        }
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.silent = true;
            Looper.run(() -> { screen.activity.pause(); screen.activity.resume(); return null; });
            Screen.check(!Looper.run(() -> screen.says("Machine · Idle")), "the status from before the app was left was shown as live");
            screen.leave();
        }
    }

    /** What may move the machine says which status it was chosen from, so that the receiver refuses it when it comes late. */
    private static void actionsSayWhen() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            double before = 1000.25 + receiver.statuses - 1;
            screen.tap("X +");
            Screen.until(() -> receiver.actions.size() == 1, 5000, "the jog");
            Screen.check(receiver.last.optDouble("as_of") >= before, "a jog did not say which status it was chosen from");
            Screen.until(() -> screen.button("Stop").isEnabled() && screen.says("acknowledged jog"), 5000, "the answer to the jog");
            screen.tap("Stop");
            Screen.until(() -> receiver.actions.size() == 2, 5000, "the Stop");
            Screen.check(!receiver.last.has("as_of") && !receiver.last.has("control_epoch"), "a Stop is not bound to a status");
            screen.leave();
        }
    }

    /** A relief that the armed job cuts with the wrong cutter is told of beside the job and before it is started. */
    private static void cautionBeforeStart() throws Exception {
        try (Receiver receiver = new Receiver()) {
            Pendant screen = new Pendant();
            screen.pair(receiver);
            receiver.caution = "That would cut too deep.";
            Thread.sleep(1500);
            Screen.check(!Looper.run(() -> screen.says("cut too deep")), "a caution without an armed job");
            receiver.caution = null;
            receiver.armed = true;
            Screen.until(() -> screen.button("Start").isEnabled(), 5000, "Start of the armed job");
            screen.tap("Start");
            Screen.check(Screen.dialog().message.toString().startsWith("Start the preview armed"), "Start asked with something to say of the cutter");
            Looper.run(() -> Screen.dialog().getButton(-2).tap());
            receiver.caution = "That would cut too deep.";
            Screen.until(() -> screen.says("cut too deep") && screen.button("Start").isEnabled(), 5000, "the caution beside the armed job");
            screen.tap("Start");
            Screen.check(Screen.dialog().message.toString().startsWith("That would cut too deep.\n\nStart the preview armed"), "Start did not ask with the caution");
            Screen.check(receiver.actions.isEmpty(), "Start was sent before the answer");
            Looper.run(() -> Screen.dialog().getButton(-1).tap());
            Screen.until(() -> receiver.actions.contains("start"), 5000, "the start after a yes");
            screen.leave();
        }
    }

    /** After pairing is switched off and on in Studio, the phone says that it needs the new link. */
    private static void anotherCertificate() throws Exception {
        Path store = Files.createTempDirectory("pocket").resolve("receiver.p12");
        new ProcessBuilder(Paths.get(System.getProperty("java.home"), "bin", "keytool").toString(), "-genkeypair", "-keyalg", "EC", "-alias", "receiver",
                "-dname", "CN=receiver", "-storetype", "PKCS12", "-storepass", "receiver", "-keystore", store.toString())
                .redirectErrorStream(true).redirectOutput(store.resolveSibling("keytool.txt").toFile()).start().waitFor();
        KeyStore keys = KeyStore.getInstance("PKCS12");
        try (InputStream in = Files.newInputStream(store)) { keys.load(in, "receiver".toCharArray()); }
        KeyManagerFactory managers = KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm());
        managers.init(keys, "receiver".toCharArray());
        SSLContext context = SSLContext.getInstance("TLS");
        context.init(managers.getKeyManagers(), null, null);
        try (Receiver receiver = new Receiver(context.getServerSocketFactory())) {
            Pendant screen = new Pendant();
            Looper.run(() -> {
                Screen.find(screen.activity.content, EditText.class).get(0).setText(receiver.link().replace("http:", "https:") + "&fp=" + new String(new char[64]).replace('\0', '0'));
                return screen.button("Pair").tap();
            });
            Screen.until(() -> screen.says("Status unavailable"), 9000, "a receiver with another certificate");
            Screen.check(Looper.run(() -> screen.says("Copy a fresh link from Studio")), "the phone did not say that it needs the new link");
            screen.leave();
        }
    }

    public static void main(String[] args) throws Exception {
        Screen.run("pendant screen checks", PendantActivityCheck::stopAgainAfterNoAnswer, PendantActivityCheck::stopWhileLeaving,
                PendantActivityCheck::stopWarningStays, PendantActivityCheck::oldStatusIsNotShown, PendantActivityCheck::anotherCertificate, PendantActivityCheck::actionsSayWhen,
                PendantActivityCheck::cautionBeforeStart);
    }
}
