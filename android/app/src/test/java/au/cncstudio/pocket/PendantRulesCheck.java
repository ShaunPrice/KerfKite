package au.cncstudio.pocket;

/** Checks the pendant's rules on a plain JVM: javac PendantRules.java PendantRulesCheck.java, then run this class. */
public final class PendantRulesCheck {
    private static int checks,failed;

    private static void check(boolean holds,String what){
        checks++;
        if(!holds){failed++;System.out.println("FAILED "+what);}
    }

    private static PendantRules idle(){
        PendantRules r=new PendantRules();
        r.paired=r.fresh=r.connected=r.pendant=r.controls=r.epoch=r.recoverable=true;r.state="Idle";return r;
    }

    private static void only(PendantRules r,String what,String... allowed){
        for(String action:new String[]{"jog","home","zero","start","pause","resume","stop"}){
            boolean expected=java.util.Arrays.asList(allowed).contains(action);
            check(r.permitted(action)==expected,what+": "+action+" should "+(expected?"":"not ")+"be offered");
        }
    }

    public static void main(String[] args){
        only(new PendantRules(),"unpaired");
        only(idle(),"idle","jog","home","zero","stop");
        PendantRules r=idle();r.armed=true;only(r,"armed","jog","home","zero","start","stop");
        r.positionLost=true;only(r,"armed without a work zero","jog","home","zero","stop");
        check(r.guidance().startsWith("Work zero is not set"),"a lost work zero is explained");
        check(!r.guidance().contains("homes"),"homing does not take the work zero of a Grbl controller");
        r.marlin=true;check(r.guidance().contains("when it homes"),"homing takes Marlin's work zero");
        r=idle();r.armed=true;r.startUnresolved=true;only(r,"a start without an answer","jog","home","zero","stop");

        // Stop, in everything that used to take it away.
        r=idle();r.fresh=false;only(r,"an old status","stop");
        for(String pending:new String[]{"start","jog","home","zero","pause","resume","stop"}){
            r=idle();r.pending=pending;only(r,"waiting for "+pending,"stop");
        }
        r=new PendantRules();r.paired=true;only(r,"no status at all","stop");
        r=idle();r.epoch=false;only(r,"an older receiver","stop");
        r=idle();r.controls=false;r.pendant=false;only(r,"no controls","stop");

        r=idle();r.active=true;r.recoverable=false;r.state="Run";only(r,"running","pause","stop");
        for(String state:new String[]{"Hold requested","Decelerating","Door open"}){
            r.state=state;only(r,state,"stop");
        }
        r.state="Hold";only(r,"held","resume","stop");

        r=idle();r.state="Alarm";r.positionLost=true;only(r,"locked","home","stop");
        check(r.guidance().contains("Use Home here"),"a locked controller is explained");
        r=idle();r.state="Fault";r.error="ALARM:1 (a limit switch was hit)";only(r,"after a limit","home","stop");
        check(r.guidance().startsWith("ALARM:1 (a limit switch was hit). Check the machine"),"a fault says what to do");
        r.recoverable=false;only(r,"a fault not yet recoverable","stop");
        check(r.guidance().equals(r.error),"a fault without a way on is given as it is");
        check(idle().guidance().isEmpty(),"nothing to say when ready");
        System.out.println(checks+" checks, "+failed+" failed");
        if(failed>0)System.exit(1);
    }
}
