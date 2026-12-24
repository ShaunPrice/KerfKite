package org.json;

public class JSONTokener {
    private final String text;
    private int at;
    public JSONTokener(String text) { this.text = text.startsWith("\ufeff") ? text.substring(1) : text; }
    public char nextClean() {
        while (at < text.length() && Character.isWhitespace(text.charAt(at))) at++;
        return at < text.length() ? text.charAt(at++) : 0;
    }
    private JSONException wrong(String what) { return new JSONException(what + " at character " + at); }
    public Object nextValue() throws JSONException {
        char c = nextClean();
        if (c == 0) throw wrong("End of input");
        if (c == '"') return string();
        if (c == '{') {
            JSONObject out = new JSONObject();
            c = nextClean();
            while (c != '}') {
                if (c != '"') throw wrong("Expected a name");
                String key = string();
                if (nextClean() != ':') throw wrong("Expected ':'");
                out.values.put(key, nextValue());
                c = nextClean();
                if (c == ',') c = nextClean(); else if (c != '}') throw wrong("Unterminated object");
            }
            return out;
        }
        if (c == '[') {
            JSONArray out = new JSONArray();
            while (true) {
                if (nextClean() == ']') return out;
                at--;
                out.values.add(nextValue());
                c = nextClean();
                if (c == ']') return out;
                if (c != ',') throw wrong("Unterminated array");
            }
        }
        int from = --at;
        while (at < text.length() && "{}[]/\\:,=;# \t\f\r\n".indexOf(text.charAt(at)) < 0) at++;
        String word = text.substring(from, at);
        if (word.equals("null")) return JSONObject.NULL;
        if (word.equals("true") || word.equals("false")) return Boolean.valueOf(word);
        try {
            long whole = Long.parseLong(word);
            if (whole == (int) whole) return (int) whole;
            return whole;
        } catch (NumberFormatException notWhole) { }
        try { return Double.valueOf(word); } catch (NumberFormatException e) { return word; }
    }
    private String string() throws JSONException {
        StringBuilder out = new StringBuilder();
        while (at < text.length()) {
            char c = text.charAt(at++);
            if (c == '"') return out.toString();
            if (c != '\\') { out.append(c); continue; }
            c = text.charAt(at++);
            if (c == 'u') { out.append((char) Integer.parseInt(text.substring(at, at + 4), 16)); at += 4; }
            else out.append(c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c);
        }
        throw wrong("Unterminated string");
    }
}
