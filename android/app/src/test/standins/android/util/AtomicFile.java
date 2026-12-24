package android.util;

import java.io.*;
import java.nio.file.Files;

public class AtomicFile {
    private final File file, partial;
    public AtomicFile(File file) { this.file = file; partial = new File(file.getPath() + ".new"); }
    public FileOutputStream startWrite() throws IOException { return new FileOutputStream(partial); }
    public void finishWrite(FileOutputStream out) { failWrite(out, true); }
    public void failWrite(FileOutputStream out) { failWrite(out, false); }
    private void failWrite(FileOutputStream out, boolean keep) {
        try { out.close(); } catch (IOException ignored) { }
        if (keep) partial.renameTo(file); else partial.delete();
    }
    public byte[] readFully() throws IOException { return Files.readAllBytes(file.toPath()); }
    public void delete() { file.delete(); }
}
