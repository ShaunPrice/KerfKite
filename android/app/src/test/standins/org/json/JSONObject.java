package org.json;

import java.util.Iterator;
import java.util.LinkedHashMap;
import java.util.Map;

/** As Android's: numbers are Integer, Long or Double, null is NULL, and a number that is not finite is refused. */
public class JSONObject {
    public static final Object NULL = new Object() {
        @Override public String toString() { return "null"; }
    };
    final Map<String, Object> values = new LinkedHashMap<>();
    public JSONObject() {}
    public JSONObject(String text) throws JSONException {
        Object value = new JSONTokener(text).nextValue();
        if (!(value instanceof JSONObject)) throw new JSONException("Not an object");
        values.putAll(((JSONObject) value).values);
    }
    static Object finite(Object value) throws JSONException {
        if (value instanceof Double && !Double.isFinite((Double) value)) throw new JSONException("Forbidden numeric value: " + value);
        return value;
    }
    static Number number(Object value) throws JSONException {
        if (value instanceof Number) return (Number) value;
        try { return Double.valueOf(String.valueOf(value)); }
        catch (NumberFormatException e) { throw new JSONException("Not a number: " + value); }
    }
    public int length() { return values.size(); }
    public Iterator<String> keys() { return values.keySet().iterator(); }
    public boolean has(String key) { return values.containsKey(key); }
    public boolean isNull(String key) { return values.get(key) == null || values.get(key) == NULL; }
    public Object remove(String key) { return values.remove(key); }
    public JSONObject put(String key, Object value) throws JSONException {
        if (value == null) values.remove(key); else values.put(key, finite(value));
        return this;
    }
    public Object opt(String key) { return values.get(key); }
    public Object get(String key) throws JSONException {
        if (opt(key) == null) throw new JSONException("No value for " + key);
        return opt(key);
    }
    public String getString(String key) throws JSONException { return String.valueOf(get(key)); }
    public double getDouble(String key) throws JSONException { return number(get(key)).doubleValue(); }
    public JSONArray getJSONArray(String key) throws JSONException {
        if (get(key) instanceof JSONArray) return (JSONArray) get(key);
        throw new JSONException(key + " is not an array");
    }
    public JSONObject getJSONObject(String key) throws JSONException {
        if (get(key) instanceof JSONObject) return (JSONObject) get(key);
        throw new JSONException(key + " is not an object");
    }
    public JSONObject optJSONObject(String key) { return opt(key) instanceof JSONObject ? (JSONObject) opt(key) : null; }
    public JSONArray optJSONArray(String key) { return opt(key) instanceof JSONArray ? (JSONArray) opt(key) : null; }
    public String optString(String key) { return optString(key, ""); }
    public String optString(String key, String missing) { return opt(key) == null ? missing : String.valueOf(opt(key)); }
    public boolean optBoolean(String key) { return Boolean.TRUE.equals(opt(key)); }
    public int optInt(String key) { return optInt(key, 0); }
    public int optInt(String key, int missing) { return opt(key) instanceof Number ? ((Number) opt(key)).intValue() : missing; }
    public double optDouble(String key) { return optDouble(key, Double.NaN); }
    public double optDouble(String key, double missing) { return opt(key) instanceof Number ? ((Number) opt(key)).doubleValue() : missing; }
    @Override public String toString() { return text(this); }

    static String text(Object value) {
        StringBuilder out = new StringBuilder();
        if (value instanceof JSONObject) {
            for (Map.Entry<String, Object> e : ((JSONObject) value).values.entrySet())
                out.append(out.length() == 0 ? "{" : ",").append(text(e.getKey())).append(':').append(text(e.getValue()));
            return out.length() == 0 ? "{}" : out.append('}').toString();
        }
        if (value instanceof JSONArray) {
            for (Object item : ((JSONArray) value).values) out.append(out.length() == 0 ? "[" : ",").append(text(item));
            return out.length() == 0 ? "[]" : out.append(']').toString();
        }
        if (value instanceof Double && !value.equals(-0d) && (Double) value == (double) ((Double) value).longValue())
            return Long.toString(((Double) value).longValue());
        if (value instanceof Number || value instanceof Boolean || value == NULL) return value.toString();
        out.append('"');
        for (char c : String.valueOf(value).toCharArray()) {
            if (c == '"' || c == '\\') out.append('\\').append(c);
            else if (c < 32) out.append(String.format("\\u%04x", (int) c));
            else out.append(c);
        }
        return out.append('"').toString();
    }
}
