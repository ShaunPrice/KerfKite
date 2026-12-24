package android.content;

import java.util.HashMap;
import java.util.Map;

/** Kept in memory: what a check leaves there outlives an activity, as a file would. */
public class SharedPreferences {
    private final Map<String, Object> values = new HashMap<>();
    public interface OnSharedPreferenceChangeListener { void onSharedPreferenceChanged(SharedPreferences prefs, String key); }
    public Map<String, ?> getAll() { return new HashMap<>(values); }
    public String getString(String key, String missing) { return values.containsKey(key) ? (String) values.get(key) : missing; }
    public boolean getBoolean(String key, boolean missing) { return values.containsKey(key) ? (Boolean) values.get(key) : missing; }
    public void registerOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener) {}
    public void unregisterOnSharedPreferenceChangeListener(OnSharedPreferenceChangeListener listener) {}
    public Editor edit() { return new Editor(); }
    public class Editor {
        private final Map<String, Object> changes = new HashMap<>();
        public Editor putString(String key, String value) { changes.put(key, value); return this; }
        public Editor putBoolean(String key, boolean value) { changes.put(key, value); return this; }
        public Editor remove(String key) { changes.put(key, null); return this; }
        public void apply() { commit(); }
        public boolean commit() {
            changes.forEach((key, value) -> { if (value == null) values.remove(key); else values.put(key, value); });
            return true;
        }
    }
}
