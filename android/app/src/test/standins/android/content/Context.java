package android.content;

import android.content.res.Resources;
import java.io.File;
import java.util.HashMap;
import java.util.Map;

public class Context {
    public static final int MODE_PRIVATE = 0;
    /** The app's private storage: a folder of the check's own. */
    public static File files;
    private static final Map<String, SharedPreferences> PREFERENCES = new HashMap<>();
    private final Resources resources = new Resources();
    private final ContentResolver resolver = new ContentResolver();
    /** As after an installation: no preference is set. */
    public static void forget() { PREFERENCES.clear(); }
    public File getFilesDir() { return files; }
    public Resources getResources() { return resources; }
    public String getString(int id) { return "string " + id; }
    public ContentResolver getContentResolver() { return resolver; }
    public SharedPreferences getSharedPreferences(String name, int mode) {
        return PREFERENCES.computeIfAbsent(name, n -> new SharedPreferences());
    }
}
