package au.cncstudio.pocket;

/**
 * What the pendant may offer for what the receiver last said, and what stands in the way of it. Nothing here is
 * Android's, so the rules are checked on any JVM (PendantRulesCheck).
 */
final class PendantRules {
    boolean paired,fresh,connected,active,armed,pendant,controls,recoverable,positionLost,epoch,startUnresolved,marlin;
    String state="",error="",pending;

    /**
     * Stop needs nothing but a pairing: not a fresh status, not an answer to the action before it, not a state in
     * which it seems to have anything to stop. What the phone believes about the machine is oldest exactly when a
     * Stop is wanted most.
     */
    boolean permitted(String action){
        if(!paired)return false;
        if("stop".equals(action))return true;
        if(!fresh || pending!=null || !connected || !epoch)return false;
        boolean idle="Idle".equalsIgnoreCase(state) && !active && error.isEmpty();
        switch(action){
            case "jog":case "zero":return idle && pendant;
            // A controller that starts locked, or was stopped, is brought back by homing.
            case "home":return pendant && !active && (idle || recoverable);
            case "start":return controls && idle && armed && !startUnresolved && !positionLost;
            case "pause":return controls && active && !holding();
            case "resume":return controls && active && "Hold".equalsIgnoreCase(state);
            default:return false;
        }
    }

    private boolean holding(){
        return state.equalsIgnoreCase("Hold") || state.startsWith("Hold:") || state.equals("Hold requested")
                || state.equals("Decelerating") || state.equals("Door open");
    }

    /** What the operator has to know for as long as it holds; empty when nothing stands in the way. */
    String guidance(){
        if(!connected)return error;
        if(!error.isEmpty())return error.contains("Unlock") || !recoverable?error:
                error+". Check the machine, then use Home here or Unlock at the workstation.";
        if("Alarm".equals(state))
            return "The controller is locked, as many are after they start. Use Home here, or Unlock at the workstation.";
        if("Door open".equals(state))return "The safety door is open and the job is held. Close it, then use Resume.";
        if(positionLost && !active)
            return "Work zero is not set: "+(marlin?"Marlin forgets it when it restarts and when it homes, and it moves with a changed M92.":
                    "the controller has restarted, was stopped while moving, or had a setting changed that moves it.")
                    +" Zero XYZ at the work origin before a job.";
        return "";
    }
}
