package android.widget;

import android.content.Context;
import android.text.InputType;
import android.text.method.DigitsKeyListener;

public class EditText extends TextView {
    private String accepted;
    public EditText(Context context) { super(context); }
    /** A number field takes digits, and with the decimal flag a point: any other character typed or pasted is left out. */
    public void setInputType(int type) {
        accepted = (type & 15) != InputType.TYPE_CLASS_NUMBER ? null : (type & InputType.TYPE_NUMBER_FLAG_DECIMAL) != 0 ? "0123456789." : "0123456789";
    }
    public void setRawInputType(int type) {}
    public void setKeyListener(DigitsKeyListener listener) { accepted = listener.accepted; }
    public void selectAll() {}
    public void setSelectAllOnFocus(boolean on) {}
    /** Typing over the whole field. */
    public void type(String text) {
        StringBuilder taken = new StringBuilder();
        for (char c : text.toCharArray()) if (accepted == null || accepted.indexOf(c) >= 0) taken.append(c);
        setText(taken.toString());
    }
}
