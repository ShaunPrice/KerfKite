package android.content;

import android.net.Uri;
import java.util.HashMap;
import java.util.Map;

public class Intent {
    public static final String ACTION_OPEN_DOCUMENT = "open", ACTION_CREATE_DOCUMENT = "create", CATEGORY_OPENABLE = "openable", EXTRA_TITLE = "title";
    private final Map<String, String> extras = new HashMap<>();
    public final String action;
    private Uri data;
    public Intent() { action = null; }
    public Intent(String action) { this.action = action; }
    public Intent(Context from, Class<?> activity) { action = activity.getSimpleName(); }
    public Intent addCategory(String category) { return this; }
    public Intent setType(String type) { return this; }
    public Intent setData(Uri uri) { data = uri; return this; }
    public Uri getData() { return data; }
    public Intent putExtra(String name, String value) { extras.put(name, value); return this; }
    public String getStringExtra(String name) { return extras.get(name); }
}
