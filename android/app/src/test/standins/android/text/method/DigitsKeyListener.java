package android.text.method;

public class DigitsKeyListener {
    public final String accepted;
    private DigitsKeyListener(String accepted) { this.accepted = accepted; }
    public static DigitsKeyListener getInstance(String accepted) { return new DigitsKeyListener(accepted); }
}
