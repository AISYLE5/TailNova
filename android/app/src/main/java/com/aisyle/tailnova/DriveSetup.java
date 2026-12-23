// SPDX-License-Identifier: BSD-3-Clause
package com.aisyle.tailnova;

/** A missing personal grant or an empty folder is not evidence that Taildrive is disabled. */
final class DriveSetup {
    private DriveSetup() {}
    static boolean guideOnError(String error,boolean wasGuide){
        if(error==null)return false;
        switch(error){
            case "drive-setup-needed":case "drive-account":case "drive-state-unknown":return true;
            // A transport failure alone does not revoke a previously confirmed capability.
            case "drive-offline":return wasGuide;
            default:return false;
        }
    }
}
