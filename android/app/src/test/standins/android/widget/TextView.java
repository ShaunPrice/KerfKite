package android.widget;

import android.content.Context;
import android.graphics.Typeface;
import android.view.View;

public class TextView extends View {
    private CharSequence text = "";
    public TextView(Context context) { super(context); }
    public void setText(CharSequence to) { text = to == null ? "" : to; }
    public void setText(int id) { text = "string " + id; }
    public CharSequence getText() { return text; }
    public void setTextSize(float size) {}
    public void setTextColor(int color) {}
    public void setTypeface(Typeface face) {}
    public void setTypeface(Typeface face, int style) {}
    public void setMinHeight(int height) {}
    public void setAllCaps(boolean on) {}
    public void setLabelFor(int id) {}
    public void setHint(CharSequence hint) {}
    public void setSingleLine() {}
    public void setError(CharSequence error) {}
}
