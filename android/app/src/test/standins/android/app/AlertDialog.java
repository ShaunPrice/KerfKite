package android.app;

import android.content.Context;
import android.content.DialogInterface;
import android.view.View;
import android.widget.Button;

public class AlertDialog implements DialogInterface {
    /** The dialogs on screen, the last on top. */
    public static final java.util.List<AlertDialog> SHOWN = new java.util.ArrayList<>();
    public CharSequence title, message;
    public View view;
    private Button positive, negative;
    private OnShowListener onShow;

    public void show() {
        SHOWN.add(this);
        if (onShow != null) onShow.onShow(this);
    }
    public void dismiss() { SHOWN.remove(this); }
    public boolean isShowing() { return SHOWN.contains(this); }
    public Button getButton(int which) { return which == BUTTON_POSITIVE ? positive : negative; }
    public void setOnShowListener(OnShowListener listener) { onShow = listener; }

    public static class Builder {
        private final AlertDialog dialog = new AlertDialog();
        private final Context context;
        public Builder(Context context) { this.context = context; }
        public Builder setTitle(CharSequence text) { dialog.title = text; return this; }
        public Builder setMessage(CharSequence text) { dialog.message = text; return this; }
        public Builder setView(View view) { dialog.view = view; return this; }
        public Builder setPositiveButton(CharSequence text, OnClickListener action) { dialog.positive = button(text, action, BUTTON_POSITIVE); return this; }
        public Builder setNegativeButton(CharSequence text, OnClickListener action) { dialog.negative = button(text, action, BUTTON_NEGATIVE); return this; }
        private Button button(CharSequence text, OnClickListener action, int which) {
            Button b = new Button(context);
            b.setText(text);
            b.setOnClickListener(v -> {
                if (action != null) action.onClick(dialog, which);
                dialog.dismiss();
            });
            return b;
        }
        public AlertDialog create() { return dialog; }
        public AlertDialog show() { dialog.show(); return dialog; }
    }
}
