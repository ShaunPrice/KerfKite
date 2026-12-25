package au.cncstudio.pocket;

import java.io.IOException;
import java.io.InputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;
import javax.net.ServerSocketFactory;
import org.json.JSONObject;

/** A Studio phone listener for the checks: it gives the status it is told to, and records what the phone sends. */
final class Receiver implements AutoCloseable {
    static final String TOKEN = "abcdefghijklmnopqrstuvwxyzABCDEF_-0123456789";
    private final ServerSocket socket;
    /** The actions that arrived, in order. */
    final List<String> actions = new CopyOnWriteArrayList<>();
    /** While true every request is read and none is answered, as on a link that has died. */
    volatile boolean silent;
    volatile int refusal;
    volatile String state = "Idle";
    volatile boolean active;
    volatile boolean armed;
    /** What Studio says about the armed job, when it says anything. */
    volatile String caution;
    volatile int statuses;
    /** The last action that arrived, whole. */
    volatile JSONObject last;

    Receiver() throws IOException { this(ServerSocketFactory.getDefault()); }
    Receiver(ServerSocketFactory sockets) throws IOException {
        socket = sockets.createServerSocket(0, 64, InetAddress.getLoopbackAddress());
        Thread thread = new Thread(() -> {
            while (true) {
                try {
                    Socket phone = socket.accept();
                    Thread answering = new Thread(() -> answer(phone));
                    answering.setDaemon(true);
                    answering.start();
                } catch (IOException closed) { return; }
            }
        });
        thread.setDaemon(true);
        thread.start();
    }

    String link() { return "http://127.0.0.1:" + socket.getLocalPort() + "/#token=" + TOKEN; }

    private void answer(Socket phone) {
        try (Socket open = phone) {
            InputStream in = open.getInputStream();
            StringBuilder head = new StringBuilder();
            for (int c; head.indexOf("\r\n\r\n") < 0; head.append((char) c)) if ((c = in.read()) < 0) return;
            int length = 0;
            for (String line : head.toString().split("\r\n"))
                if (line.toLowerCase().startsWith("content-length:")) length = Integer.parseInt(line.substring(15).trim());
            byte[] body = new byte[length];
            for (int got = 0; got < length; ) { int n = in.read(body, got, length - got); if (n < 0) return; got += n; }
            boolean status = head.toString().startsWith("GET");
            if (!status) {
                last = new JSONObject(new String(body, StandardCharsets.UTF_8));
                actions.add(last.getString("action"));
            }
            if (silent) { while (in.read() >= 0) { } return; }
            String text = refusal != 0 ? "{\"error\":\"refused\"}" : !status ? "{\"ok\":true}" : new JSONObject().put("connected", true).put("simulated", false)
                    .put("state", state).put("active", active).put("armed", armed).put("caution", caution).put("pendant", true).put("controls", true).put("recoverable", true)
                    .put("control_epoch", "epoch").put("as_of", 1000.25 + statuses).put("protocol", "grbl").toString();
            open.getOutputStream().write(("HTTP/1.1 " + (refusal != 0 ? refusal + " No" : "200 OK") + "\r\nContent-Type: application/json\r\nContent-Length: "
                    + text.length() + "\r\nConnection: close\r\n\r\n" + text).getBytes(StandardCharsets.UTF_8));
            if (status) statuses++;
        } catch (Exception gone) { /* the phone gave up */ }
    }

    /** The receiver is gone: a connection to it is refused. */
    void end() throws IOException { socket.close(); }
    @Override public void close() throws IOException { end(); }
}
