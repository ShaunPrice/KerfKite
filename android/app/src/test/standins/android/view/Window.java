package android.view;

public class Window {
    public int flags;
    public void addFlags(int add) { flags |= add; }
    public void clearFlags(int clear) { flags &= ~clear; }
}
