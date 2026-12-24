package android.view;

import android.content.Context;

public class ViewGroup extends View {
    public final java.util.List<View> children = new java.util.ArrayList<>();
    public static class LayoutParams { public LayoutParams(int width, int height) {} }
    public ViewGroup(Context context) { super(context); }
    public void addView(View child) { children.add(child); }
    public void addView(View child, LayoutParams params) { children.add(child); }
    public void removeAllViews() { children.clear(); }
}
