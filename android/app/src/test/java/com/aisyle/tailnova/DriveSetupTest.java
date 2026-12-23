package com.aisyle.tailnova;
public final class DriveSetupTest {
    private static void check(boolean ok){if(!ok)throw new AssertionError();}
    public static void main(String[] args){
        for(boolean wasGuide:new boolean[]{false,true}){
            for(String code:new String[]{"drive-setup-needed","drive-account","drive-state-unknown"})
                check(DriveSetup.guideOnError(code,wasGuide));
            for(String code:new String[]{null,"drive-denied","drive-not-found","drive-list-limit","invalid command"})
                check(!DriveSetup.guideOnError(code,wasGuide));
            check(DriveSetup.guideOnError("drive-offline",wasGuide)==wasGuide);
        }
        System.out.println("PASS Android Taildrive setup state");
    }
}
