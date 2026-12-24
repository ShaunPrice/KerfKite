package android.widget;

public class CompoundButton extends Button {
    public interface OnCheckedChangeListener { void onCheckedChanged(CompoundButton button, boolean checked); }
    private OnCheckedChangeListener listener;
    private boolean checked;
    public CompoundButton(android.content.Context context) { super(context); }
    public void setOnCheckedChangeListener(OnCheckedChangeListener to) { listener = to; }
    public void setChecked(boolean on) {
        if (on == checked) return;
        checked = on;
        if (listener != null) listener.onCheckedChanged(this, on);
    }
}
