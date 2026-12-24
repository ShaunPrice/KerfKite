package android.widget;

import android.view.ViewGroup;

public class LinearLayout extends ViewGroup {
    public static final int VERTICAL = 1;
    public static class LayoutParams extends ViewGroup.LayoutParams {
        public LayoutParams(int width, int height) { super(width, height); }
        public LayoutParams(int width, int height, float weight) { super(width, height); }
        public void setMargins(int left, int top, int right, int bottom) {}
    }
    public LinearLayout(android.content.Context context) { super(context); }
    public void setOrientation(int to) {}
}
