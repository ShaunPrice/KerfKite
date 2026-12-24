package android.app;

import android.content.Context;
import android.content.Intent;
import android.os.Bundle;
import android.view.View;
import android.view.Window;

/** The part of an activity Pocket uses. A check starts, pauses, recreates and finishes one as Android would. */
public class Activity extends Context {
    public static final int RESULT_OK = -1;
    private final Window window = new Window();
    private Object retained;
    private boolean finishing, destroyed;
    public View content;
    public Intent started;

    protected void onCreate(Bundle state) {}
    protected void onResume() {}
    protected void onPause() {}
    protected void onDestroy() { destroyed = true; }
    protected void onActivityResult(int request, int result, Intent data) {}
    public Object onRetainNonConfigurationInstance() { return null; }
    public Object getLastNonConfigurationInstance() { return retained; }
    public Window getWindow() { return window; }
    public void setContentView(View view) { content = view; }
    public void startActivity(Intent intent) { started = intent; }
    public void startActivityForResult(Intent intent, int request) { started = intent; }
    public void runOnUiThread(Runnable work) { new android.os.Handler(android.os.Looper.getMainLooper()).post(work); }
    public boolean isFinishing() { return finishing; }
    public boolean isDestroyed() { return destroyed; }

    // What the system does, for the checks.
    public void open(Object kept) { retained = kept; onCreate(null); onResume(); }
    public void pause() { onPause(); }
    public void resume() { onResume(); }
    public void result(int request, int result, Intent data) { onActivityResult(request, result, data); }
    /** A turn of the phone: this activity goes and another of its class takes over what it hands on. */
    public Object turn() { onPause(); Object kept = onRetainNonConfigurationInstance(); onDestroy(); return kept; }
    public void leave() { finishing = true; onPause(); onDestroy(); }
}
