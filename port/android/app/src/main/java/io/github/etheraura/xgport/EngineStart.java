package io.github.etheraura.xgport;

import android.content.Intent;
import android.content.SharedPreferences;

import java.util.UUID;

/** The requested scene or Debug menu stays private. Only the next activity gets its ticket. */
final class EngineStart {
    private static final String START = "engine-start";
    private static final String TICKET = "engine-restart";

    static void put(SharedPreferences prefs, Intent next, String start) {
        next.removeExtra(TICKET);
        next.setFlags(next.getFlags() & ~Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY);
        if (start == null) {
            prefs.edit().remove(START).commit();
            return;
        }
        String ticket = UUID.randomUUID().toString();
        if (prefs.edit().putString(START, ticket + ":" + start).commit()) next.putExtra(TICKET, ticket);
    }

    static String take(SharedPreferences prefs, Intent intent, boolean restored) {
        String ticket = intent.getStringExtra(TICKET);
        intent.removeExtra(TICKET);
        String saved = prefs.getString(START, null);
        if (saved == null || !prefs.edit().remove(START).commit()) return null;
        // Android keeps its own copy of the task intent, even after removeExtra.
        if (restored || (intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0
                || ticket == null || !saved.startsWith(ticket + ":")) return null;
        return saved.substring(ticket.length() + 1);
    }
}
