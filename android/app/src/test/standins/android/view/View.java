package android.view;

import android.content.Context;
import android.content.res.Resources;
import android.graphics.Canvas;

public class View {
    public static final int VISIBLE = 0, GONE = 8, ACCESSIBILITY_LIVE_REGION_POLITE = 1, IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS = 8;
    private final Context context;
    private CharSequence description;
    private OnClickListener onClick;
    private boolean enabled = true;
    private int visibility, id;
    private static int ids;
    public interface OnClickListener { void onClick(View view); }
    public interface OnApplyWindowInsetsListener { WindowInsets onApplyWindowInsets(View view, WindowInsets insets); }
    public View(Context context) { this.context = context; }
    public Context getContext() { return context; }
    public Resources getResources() { return context.getResources(); }
    public void setContentDescription(CharSequence text) { description = text; }
    public CharSequence getContentDescription() { return description; }
    public void setEnabled(boolean on) { enabled = on; }
    public boolean isEnabled() { return enabled; }
    public void setVisibility(int to) { visibility = to; }
    public int getVisibility() { return visibility; }
    public void setOnClickListener(OnClickListener listener) { onClick = listener; }
    public boolean performClick() { if (onClick != null) onClick.onClick(this); return onClick != null; }
    /** A finger on the view: nothing happens while it is disabled. */
    public boolean tap() { return enabled && performClick(); }
    public boolean onTouchEvent(MotionEvent event) { return false; }
    protected void onDraw(Canvas canvas) {}
    public void invalidate() {}
    public int getWidth() { return 400; }
    public int getHeight() { return 200; }
    public void setPadding(int left, int top, int right, int bottom) {}
    public void setBackgroundColor(int color) {}
    public void setSelected(boolean selected) {}
    public void setSaveEnabled(boolean on) {}
    public void setMinimumHeight(int height) {}
    public void setId(int to) { id = to; }
    public int getId() { return id; }
    public static int generateViewId() { return ++ids; }
    public void setAccessibilityLiveRegion(int mode) {}
    public void setImportantForAutofill(int mode) {}
    public void setOnApplyWindowInsetsListener(OnApplyWindowInsetsListener listener) {}
}
