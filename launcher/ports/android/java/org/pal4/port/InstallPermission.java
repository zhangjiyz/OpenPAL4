package org.pal4.port;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.provider.Settings;

/** One settings round trip. Never retain the Activity across configuration changes. */
final class InstallPermission {
    enum Next { IGNORE, EXPLAIN, DOWNLOAD, COMMIT, RECHECK }

    private boolean pending;

    boolean pending() { return pending; }
    void clear() { pending = false; }

    boolean begin() {
        if (pending) return false;
        pending = true;
        return true;
    }

    Next returned(boolean granted, int session, boolean hasUpdate) {
        if (!pending) return Next.IGNORE;
        clear(); // onActivityResult and onResume can both observe the same grant.
        if (!granted) return Next.EXPLAIN;
        if (session >= 0) return Next.COMMIT;
        return hasUpdate ? Next.DOWNLOAD : Next.RECHECK;
    }

    static boolean openSettings(Activity activity, int request) {
        try {
            activity.startActivityForResult(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                Uri.parse("package:" + activity.getPackageName())), request);
            return true;
        } catch (RuntimeException unavailable) {
            // Some vendor settings apps only support the list, not a package URI.
            try {
                activity.startActivityForResult(new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES), request);
                return true;
            } catch (RuntimeException noSettings) {
                return false;
            }
        }
    }
}
