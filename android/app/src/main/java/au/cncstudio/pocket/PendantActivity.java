package au.cncstudio.pocket;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.graphics.Typeface;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.view.View;
import android.view.WindowManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import org.json.JSONObject;

public final class PendantActivity extends Activity {
    private static final double[] STEPS={0.1,0.5,1,5,10};
    private static final int[] FEEDS={50,100,250,500,1000};
    private static final long FRESH_MS=3500;
    private final Handler main=new Handler(Looper.getMainLooper());
    private final ExecutorService network=Executors.newSingleThreadExecutor();
    // Each Stop has a thread of its own: it waits for no other request, not even for an earlier Stop or the
    // status that is asked for after it, which take seconds to give up when the link has died.
    private final ExecutorService priority=Executors.newCachedThreadPool();
    private final Map<Button,String> commands=new LinkedHashMap<>();
    private volatile int generation;
    private volatile boolean foreground;
    private volatile long updated;
    private long shown; // when the status on the screen was read; 0 when none is shown
    private PendantClient client;
    private JSONObject snapshot;
    private boolean polling, staleFeedback, startUnresolved, stopUnanswered;
    private String pendingAction;
    private int sent; // the generation of the last command: its outcome is the one to tell
    private int notices=-1;
    private final Runnable pollTick=this::poll;
    private LinearLayout page,pairFields;
    private EditText link;
    private TextView machine,position,armed,attention,feedback;
    private Button disconnect;
    private ScreenAwakeSwitch screenAwake;
    private Spinner increment,feed;
    private AlertDialog confirm;
    private static final int SCAN=1;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        ScrollView scroll=new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xfff5f7f5);
        scroll.setOnApplyWindowInsetsListener((v,insets)->{
            v.setPadding(insets.getSystemWindowInsetLeft(),insets.getSystemWindowInsetTop(),
                    insets.getSystemWindowInsetRight(),insets.getSystemWindowInsetBottom());return insets;
        });
        page=column();page.setPadding(dp(16),dp(12),dp(16),dp(24));scroll.addView(page);setContentView(scroll);
        title("CNC pendant",26);
        page.addView(text("Reach the Studio receiver over Wi-Fi, USB tethering or Bluetooth tethering. Scan the QR code shown by Studio, or paste its pairing link.",15));
        pairFields=column();page.addView(pairFields);
        pairFields.addView(text("Pair with the machine receiver",17));
        link=new EditText(this);
        link.setHint("Monitor pairing link");link.setContentDescription("Monitor pairing link");
        link.setSingleLine();link.setSaveEnabled(false);
        link.setInputType(InputType.TYPE_CLASS_TEXT|InputType.TYPE_TEXT_VARIATION_PASSWORD|
                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        link.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        pairFields.addView(link);pairFields.addView(button("Pair",this::pair));
        pairFields.addView(button("Scan QR code",()->startActivityForResult(new Intent(this,ScanActivity.class),SCAN)));
        machine=text("Unpaired",20);machine.setContentDescription("Machine status");page.addView(machine);
        position=text("Position unavailable",16);position.setContentDescription("Controller position unavailable");page.addView(position);
        armed=text("",15);page.addView(armed);
        attention=text("",16);attention.setTypeface(Typeface.DEFAULT,Typeface.BOLD);attention.setTextColor(0xff8a2323);
        attention.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);attention.setVisibility(View.GONE);
        page.addView(attention);
        feedback=text("",15);feedback.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        page.addView(feedback);
        screenAwake=new ScreenAwakeSwitch(this);page.addView(screenAwake);
        title("Jog",19);
        LinearLayout options=row(),steps=column(),rates=column();
        page.addView(options);options.addView(steps,half());options.addView(rates,half());
        steps.addView(text("Increment · mm",14)); rates.addView(text("Feed · mm/min",14));
        increment=spinner("Jog increment (mm)",new String[]{"0.1","0.5","1","5","10"});
        feed=spinner("Jog feed (mm/min)",new String[]{"50","100","250","500","1000"});
        feed.setSelection(1);steps.addView(increment);rates.addView(feed);
        for(String axis:new String[]{"X","Y","Z"}) {
            LinearLayout group=row();page.addView(group);
            for(int sign:new int[]{-1,1}) {
                Button b=commandButton("jog",axis+(sign<0?" −":" +"),()->jog(axis,sign));
                b.setContentDescription("Jog "+axis+(sign<0?" negative":" positive"));group.addView(b,half());
            }
        }
        LinearLayout origin=row();page.addView(origin);
        origin.addView(commandButton("home","Home",()->ask("home","Home","Home the connected machine? The axes will move.")),half());
        origin.addView(commandButton("zero","Zero XYZ",()->ask("zero","Zero XYZ","Set the current work coordinates to zero on all three axes?")),half());
        title("Job control",19);
        LinearLayout run=row(),hold=row();page.addView(run);page.addView(hold);
        run.addView(commandButton("start","Start",()->ask("start","Start",caution("\n\n")+"Start the preview armed at the receiver? Check the machine area is clear.")),half());
        run.addView(commandButton("stop","Stop",()->send("stop",null,0,0)),half());
        hold.addView(commandButton("pause","Pause",()->send("pause",null,0,0)),half());
        hold.addView(commandButton("resume","Resume",()->send("resume",null,0,0)),half());
        disconnect=button("Forget pairing",()->forget("Pairing cleared."));page.addView(disconnect);
        updateControls();
    }

    private int dp(int value) {return Math.round(getResources().getDisplayMetrics().density*value);}
    private LinearLayout column(){LinearLayout layout=new LinearLayout(this);layout.setOrientation(LinearLayout.VERTICAL);return layout;}
    private LinearLayout row(){return new LinearLayout(this);}
    private LinearLayout.LayoutParams half(){return new LinearLayout.LayoutParams(0,-2,1);}
    private TextView text(String label,int sp){TextView t=new TextView(this);t.setText(label);t.setTextSize(sp);t.setTextColor(0xff203a39);return t;}
    private void title(String label,int size){TextView t=text(label,size);t.setTypeface(Typeface.DEFAULT,Typeface.BOLD);t.setPadding(0,dp(8),0,dp(4));page.addView(t);}
    private Button button(String label,Runnable onTap){Button b=new Button(this);b.setText(label);b.setAllCaps(false);b.setMinHeight(dp(48));b.setOnClickListener(v->onTap.run());return b;}
    private Button commandButton(String action,String label,Runnable onTap){Button b=button(label,onTap);commands.put(b,action);return b;}
    private Spinner spinner(String name,String[] values){
        Spinner s=new Spinner(this);s.setContentDescription(name);
        ArrayAdapter<String> adapter=new ArrayAdapter<>(this,android.R.layout.simple_spinner_item,values);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);s.setAdapter(adapter);return s;
    }

    /** A link read by the scanner is paired exactly as a pasted one, including the question before plain HTTP. */
    @Override protected void onActivityResult(int request,int result,Intent data){
        super.onActivityResult(request,result,data);
        if(request!=SCAN || result!=RESULT_OK || data==null || client!=null)return;
        String scanned=data.getStringExtra(ScanActivity.LINK);
        if(scanned==null)return;
        link.setText(scanned);pair();
    }
    private void pair(){
        PendantClient candidate;
        try {candidate=new PendantClient(link.getText().toString());}
        catch(IllegalArgumentException e){feedback.setText(e.getMessage());return;}
        if(candidate.cleartext){
            confirm=new AlertDialog.Builder(this).setTitle("Use unencrypted HTTP?")
                    .setMessage("The pairing token and commands can be read on this network. Use HTTP only on a trusted private link to "+candidate.origin+".")
                    .setNegativeButton("Cancel",null).setPositiveButton("Use HTTP",(d,w)->connect(candidate)).show();
        } else connect(candidate);
    }
    private void connect(PendantClient candidate){
        forget("");client=candidate;link.setText("");pairFields.setVisibility(View.GONE);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_SECURE);
        machine.setContentDescription("Machine status: Connecting");machine.setText("Connecting");updateControls();poll();
    }
    private void forget(String message){
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        ++generation;client=null;updated=shown=0;snapshot=null;pendingAction=null;startUnresolved=false;polling=stopUnanswered=staleFeedback=false;
        main.removeCallbacksAndMessages(null);link.setText("");pairFields.setVisibility(View.VISIBLE);
        machine.setContentDescription("Machine status: Unpaired");machine.setText("Unpaired");
        position.setContentDescription("Controller position unavailable");position.setText("Position unavailable");armed.setText("");attend("");notices=-1;feedback.setText(message);updateControls();
    }

    private boolean fresh(){return foreground && updated>0 && SystemClock.elapsedRealtime()-updated<FRESH_MS;}
    private String controlEpoch(){
        Object epoch=snapshot==null?null:snapshot.opt("control_epoch");
        return epoch instanceof String?(String)epoch:"";
    }
    /** What Studio says about the armed job, such as a relief that is cut with another cutter than it was made for. */
    private String caution(String after){
        String about=snapshot==null || !snapshot.optBoolean("armed") || snapshot.isNull("caution")?"":snapshot.optString("caution");
        return about.isEmpty()?"":about+after;
    }
    private PendantRules rules(){
        PendantRules r=new PendantRules();
        r.paired=foreground && client!=null;r.fresh=fresh();r.pending=pendingAction;r.startUnresolved=startUnresolved;
        JSONObject s=snapshot;
        if(s==null)return r;
        r.connected=s.optBoolean("connected");r.active=s.optBoolean("active");r.armed=s.optBoolean("armed");
        r.pendant=s.optBoolean("pendant");r.controls=s.optBoolean("controls");r.recoverable=s.optBoolean("recoverable");
        r.positionLost=s.optBoolean("position_lost");r.marlin="marlin".equals(s.optString("protocol"));r.epoch=!controlEpoch().isEmpty();r.state=s.optString("state");
        r.error=s.isNull("error")?"":s.optString("error");return r;
    }
    private void attend(String message){
        if(!message.contentEquals(attention.getText()))attention.setText(message);
        attention.setVisibility(message.isEmpty()?View.GONE:View.VISIBLE);
    }
    private void updateControls(){
        PendantRules rules=rules();
        for(Map.Entry<Button,String> entry:commands.entrySet())entry.getKey().setEnabled(rules.permitted(entry.getValue()));
        if(disconnect!=null)disconnect.setVisibility(client==null?View.GONE:View.VISIBLE);
    }
    /** No status is shown any more: what the machine did last is not what it is doing. */
    private void blank(){
        shown=0;machine.setContentDescription("Live status unavailable");machine.setText("Live status unavailable");
        position.setContentDescription("Controller position unavailable");position.setText("Position unavailable");armed.setText("");attend("");
    }
    private void stale(String reason){
        snapshot=null;updated=0;blank();
        // That a Stop got no answer matters more than why there is no status now.
        if(!stopUnanswered){feedback.setText(reason);staleFeedback=true;}
        updateControls();
    }
    private void showState(JSONObject state){
        if(staleFeedback){feedback.setText("");staleFeedback=false;}
        String protocol=state.optString("protocol","");
        String mode=state.optBoolean("simulated")?"Simulator":"Machine";
        String current=state.optBoolean("connected")?state.optString("state","Unknown"):"Disconnected";
        machine.setText(mode+" · "+current+(protocol.isEmpty()?"":" · "+protocol));
        machine.setContentDescription("Machine status: "+machine.getText());
        // Work coordinates, when the controller has said where they are: those are what the operator set.
        JSONObject work=state.optJSONObject("work_position");
        JSONObject xyz=work!=null?work:state.optJSONObject("position");
        if(xyz!=null && Double.isFinite(xyz.optDouble("x")) && Double.isFinite(xyz.optDouble("y")) && Double.isFinite(xyz.optDouble("z"))){
            String basis=xyz.optString("basis","");
            if("WPos".equals(basis))basis="Work";else if("MPos".equals(basis))basis="Machine";
            position.setText(String.format(Locale.ROOT,"%sX %.3f   Y %.3f   Z %.3f mm",
                    basis.isEmpty()?"":basis+" · ",xyz.optDouble("x"),xyz.optDouble("y"),xyz.optDouble("z")));
        }else position.setText("Position unavailable");
        position.setContentDescription("Controller position: "+position.getText());
        String control=state.optBoolean("pendant")?"Manual controls enabled":"Manual controls unavailable";
        String job=state.optBoolean("armed")?"Job armed":state.optBoolean("active")?
                "Job "+state.optInt("progress")+"%":"No job armed";
        if(!state.optBoolean("armed") || state.optBoolean("active"))startUnresolved=false;
        if(controlEpoch().isEmpty() && state.optBoolean("controls"))
            control="Update the Studio receiver for motion controls";
        armed.setText(control+" · "+job+(caution("").isEmpty()?"":"\n"+caution("")));
        attend(rules().guidance());
        // A refused command is said once, when it comes; the line is then free for what is done next.
        int count=state.optInt("notices");
        if(notices>=0 && count>notices && !state.isNull("notice"))feedback.setText("The controller refused the command: "+state.optString("notice"));
        notices=count;
    }
    private void poll(){poll(network);}
    private void poll(ExecutorService worker){
        if(!foreground || client==null || polling || pendingAction!=null)return;
        polling=true;int ticket=generation;
        PendantClient session=client;
        worker.execute(()->{
            try {
                JSONObject state=session.status();
                main.post(()->{
                    if(ticket!=generation || !foreground)return;
                    polling=false;snapshot=state;updated=shown=SystemClock.elapsedRealtime();
                    showState(state);updateControls();schedule(ticket);
                });
            }catch(Exception e){
                main.post(()->{
                    if(ticket!=generation || !foreground)return;
                    polling=false;
                    if(e instanceof PendantClient.PairingExpired)forget(stopUnanswered?feedback.getText().toString():readable(e));
                    else{stale("Status unavailable. "+readable(e));schedule(ticket);}
                });
            }
        });
    }
    private void schedule(int ticket){
        main.removeCallbacks(pollTick);main.postDelayed(pollTick,1000);
        long sample=updated;
        if(sample>0)main.postDelayed(()->{
            // While a command waits for its answer the status goes, and what is said about the command stays.
            if(ticket==generation && sample==updated && !fresh())stale("Waiting for a fresh receiver status.");
            else if(sample==shown)blank();
        },FRESH_MS);
    }

    private void jog(String axis,int sign){
        double distance=STEPS[increment.getSelectedItemPosition()]*sign;
        int rate=FEEDS[feed.getSelectedItemPosition()];
        send("jog",axis,distance,rate);
    }
    private void ask(String action,String label,String prompt){
        if(!rules().permitted(action))return;
        final int decision=generation;
        final String chosenEpoch=controlEpoch();
        confirm=new AlertDialog.Builder(this).setTitle(label).setMessage(prompt)
                .setNegativeButton("Cancel",null).setPositiveButton(label,(dialog,which)->{
                    if(decision!=generation || !chosenEpoch.equals(controlEpoch())){
                        feedback.setText("Receiver state changed. Review it before confirming again.");return;
                    }
                    send(action,null,0,0);
                }).show();
    }
    private static String readable(Exception e){
        if(e instanceof org.json.JSONException)return "The monitor returned an unreadable response.";
        // Pocket's own answer about the certificate of the pairing link, which TLS wraps in one of its errors.
        for(Throwable cause=e;cause!=null;cause=cause.getCause())if(cause instanceof PinnedTls.Refused)return cause.getMessage();
        if(e instanceof javax.net.ssl.SSLException)return "Check the monitor certificate, trusted CA and server name.";
        if(e instanceof java.net.SocketTimeoutException)return "The receiver timed out.";
        if(e instanceof java.net.UnknownHostException || e instanceof java.net.ConnectException)return "Check the monitor address and network connection.";
        String message=e.getMessage();return message==null?"Receiver request failed.":message;
    }
    private void send(String action,String axis,double distance,int rate){
        boolean stop="stop".equals(action);
        if(!rules().permitted(action)){
            feedback.setText("Wait for a fresh, permitted receiver state.");return;
        }
        final String epoch=controlEpoch();
        final Object asOf=snapshot==null?null:snapshot.opt("as_of");
        final long statusTime=updated;
        final int ticket=sent=++generation;
        final PendantClient session=client;
        final ExecutorService worker=stop?priority:network;
        pendingAction=action;polling=stopUnanswered=staleFeedback=false;main.removeCallbacks(pollTick);
        if("start".equals(action)){
            startUnresolved=true;
            feedback.setText("Start requested. Stop is available while the receiver confirms the job.");
        }else if(stop)feedback.setText("Stop sent. Waiting for the receiver.");
        updateControls();
        worker.execute(()->{
            // A Stop that was tapped is sent, whatever happened since: another tap, a locked screen, a call.
            if(!stop && (ticket!=generation || !foreground))return;
            String message;boolean failed=false;
            if(!stop && SystemClock.elapsedRealtime()-statusTime>=FRESH_MS)
                message="Status expired before sending. Check the current machine state.";
            else try{
                session.command(action,axis,distance,rate,epoch,asOf);
                message="Receiver acknowledged "+action+".";
            }catch(Exception e){
                failed=true;
                message=stop?readable(e)+" The machine may not have stopped. Press Stop again, or use the machine\u2019s own stop.":
                        readable(e)+" Check the machine state before trying another action.";
            }
            final String result=message;final boolean unanswered=stop && failed;
            runOnUiThread(()->{
                // A superseding Stop, new pairing, or background transition owns subsequent UI. What became of a
                // Stop is still told to someone who left the screen meanwhile and comes back.
                if(ticket!=generation || !foreground){
                    if(stop && ticket==sent && client==session){stopUnanswered=unanswered;feedback.setText(result);}
                    return;
                }
                pendingAction=null;updated=0;snapshot=null;stopUnanswered=unanswered;feedback.setText(result);updateControls();
                poll(worker); // A delayed ordinary POST cannot obstruct the status check after Stop.
            });
        });
    }
    @Override protected void onResume(){super.onResume();screenAwake.resume();foreground=true;updateControls();poll();}
    @Override protected void onPause(){
        screenAwake.pause();
        foreground=false;++generation;updated=0;snapshot=null;polling=false;pendingAction=null;main.removeCallbacksAndMessages(null);
        if(confirm!=null && confirm.isShowing())confirm.dismiss();
        if(client!=null)blank();
        updateControls();super.onPause();
    }
    @Override protected void onDestroy(){client=null;network.shutdownNow();priority.shutdown();super.onDestroy();}
}
