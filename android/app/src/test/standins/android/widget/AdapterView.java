package android.widget;

import android.view.View;

public class AdapterView<T> extends android.view.ViewGroup {
    public interface OnItemSelectedListener {
        void onItemSelected(AdapterView<?> parent, View view, int position, long id);
        void onNothingSelected(AdapterView<?> parent);
    }
    private OnItemSelectedListener listener;
    private int selected;
    public AdapterView(android.content.Context context) { super(context); }
    public void setOnItemSelectedListener(OnItemSelectedListener to) { listener = to; }
    public void setSelection(int position) {
        if (position == selected) return;
        selected = position;
        if (listener != null) listener.onItemSelected(this, null, position, position);
    }
    public int getSelectedItemPosition() { return selected; }
}
