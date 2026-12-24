package org.json;

import java.util.ArrayList;
import java.util.List;

public class JSONArray {
    final List<Object> values = new ArrayList<>();
    public int length() { return values.size(); }
    public JSONArray put(Object value) { values.add(value); return this; }
    public JSONArray put(int value) { values.add(value); return this; }
    public JSONArray put(double value) throws JSONException { values.add(JSONObject.finite(value)); return this; }
    public Object opt(int i) { return i < 0 || i >= values.size() ? null : values.get(i); }
    public Object get(int i) throws JSONException {
        if (opt(i) == null) throw new JSONException("No value at " + i);
        return opt(i);
    }
    public double getDouble(int i) throws JSONException { return JSONObject.number(get(i)).doubleValue(); }
    public int getInt(int i) throws JSONException { return JSONObject.number(get(i)).intValue(); }
    public JSONArray getJSONArray(int i) throws JSONException {
        if (get(i) instanceof JSONArray) return (JSONArray) get(i);
        throw new JSONException("Value at " + i + " is not an array");
    }
    public JSONObject getJSONObject(int i) throws JSONException {
        if (get(i) instanceof JSONObject) return (JSONObject) get(i);
        throw new JSONException("Value at " + i + " is not an object");
    }
    public JSONObject optJSONObject(int i) { return opt(i) instanceof JSONObject ? (JSONObject) opt(i) : null; }
    @Override public String toString() { return JSONObject.text(this); }
}
