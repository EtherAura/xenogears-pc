// The game's look for the app's own Android views (xg-yop1v): what shows before the game draws, or
// when it cannot (a GPU it cannot run, a game library that did not load, the crash report), which the
// game's renderer cannot draw. The online battle's Connecting screen set it
// (res/layout/netplay_connecting.xml): the menu's window (res/drawable/menu_message_frame.xml) over
// what is on the screen, dimming nothing (as the game's message box does), and white text with the
// menu's blue shadow; here also the menu's red pointer at the chosen entry
// (res/drawable/menu_pointer.xml) and its red scroll bar (port/src/ui/skin.cpp). The game's font is
// on the disc, which these come before: a monospace one, as the Connecting screen's.
//
// Entries (Menu) work as the game's menu does: one is always chosen, its pointer showing, touch or
// not; a controller's or a keyboard's up and down move it, A (or Enter) takes it, B (or Escape) goes
// back, L1 and R1 (or Page Up and Page Down) scroll the text beside it, and a touch takes the entry
// touched. The entries take no Android focus: a key pressed after a touch would otherwise only leave
// touch mode (ViewRootImpl gives a view the focus then, and the key is spent on that).
package io.github.etheraura.xgport;

import android.app.Activity;
import android.app.Dialog;
import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.animation.AlphaAnimation;
import android.view.animation.Animation;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.function.IntConsumer;

final class MenuLook {
    static final int TEXT = 0xFFFFFFFF;
    static final int SHADOW = 0xFF302073;       // the Connecting screen's
    static final int SCROLL_THUMB = 0xFFCC0F0F; // the menu's red scroll bar (skin.cpp ScrollbarGrab)
    static final int SCROLL_TRACK = 0x59000000;
    static final int SELECTION = 0x738C8CD9;    // selected text (skin.cpp TextSelectedBg)

    private MenuLook() {
    }

    static int dp(Context context, float value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }

    /** Text as the menu's: white, monospace, with the blue shadow. */
    static TextView text(Context context, CharSequence s, float sp) {
        TextView t = new TextView(context);
        t.setText(s);
        t.setTypeface(Typeface.MONOSPACE);
        t.setTextColor(TEXT);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setShadowLayer(1, 1, 2, SHADOW);
        return t;
    }

    /** The status light's pulse (res/drawable/menu_status_light.xml), as the Connecting screen's. */
    static void pulse(View light) {
        AlphaAnimation pulse = new AlphaAnimation(1f, 0.35f);
        pulse.setDuration(700);
        pulse.setRepeatMode(Animation.REVERSE);
        pulse.setRepeatCount(Animation.INFINITE);
        light.startAnimation(pulse);
    }

    /** The menu's window: a vertical box in its frame, padded as the Connecting screen's. */
    static LinearLayout window(Context context) {
        LinearLayout w = new LinearLayout(context);
        w.setOrientation(LinearLayout.VERTICAL);
        w.setBackgroundResource(R.drawable.menu_message_frame);
        w.setPadding(dp(context, 24), dp(context, 16), dp(context, 24), dp(context, 16));
        return w;
    }

    /** A scroll view with the menu's red scroll bar, always shown while there is more to see. Not
     *  focusable (the class header). */
    static ScrollView scroll(Context context) {
        ScrollView s = new ScrollView(context);
        s.setFocusable(View.NOT_FOCUSABLE);
        s.setVerticalScrollbarThumbDrawable(new ColorDrawable(SCROLL_THUMB));
        s.setVerticalScrollbarTrackDrawable(new ColorDrawable(SCROLL_TRACK));
        s.setScrollBarSize(dp(context, 4));
        s.setScrollbarFadingEnabled(false);
        return s;
    }

    /** The menu's entries, one under the other, the chosen one with the pointer. */
    static final class Menu {
        private final Context context;
        private final LinearLayout view;
        private final ArrayList<TextView> entries = new ArrayList<>();
        private final ArrayList<Runnable> actions = new ArrayList<>();
        private int chosen;
        private int held; // the key whose press began here: taken at its release (0 for none)
        private Runnable back;
        private ScrollView scrolls;

        Menu(Context context) {
            this.context = context;
            view = new LinearLayout(context);
            view.setOrientation(LinearLayout.VERTICAL);
        }

        View view() {
            return view;
        }

        int size() {
            return entries.size();
        }

        int chosen() {
            return chosen;
        }

        /** What B, Escape and Back do (nothing without it). */
        void back(Runnable action) {
            back = action;
        }

        /** The text L1 and R1 scroll (and up and down, with a single entry). */
        void scrolls(ScrollView scroll) {
            scrolls = scroll;
        }

        TextView add(CharSequence label, Runnable action) {
            int at = entries.size();
            TextView e = text(context, label, 16);
            Drawable pointer = context.getDrawable(R.drawable.menu_pointer).mutate();
            e.setCompoundDrawablesRelativeWithIntrinsicBounds(pointer, null, null, null);
            e.setCompoundDrawablePadding(dp(context, 10));
            e.setGravity(Gravity.CENTER_VERTICAL);
            e.setMinHeight(dp(context, 44));
            e.setPaddingRelative(0, dp(context, 4), dp(context, 8), dp(context, 4));
            e.setFocusable(View.NOT_FOCUSABLE);
            e.setOnClickListener(v -> {
                choose(at);
                take();
            });
            entries.add(e);
            actions.add(action);
            view.addView(e);
            choose(chosen);
            return e;
        }

        void choose(int at) {
            if (entries.isEmpty()) return;
            chosen = Math.max(0, Math.min(at, entries.size() - 1));
            for (int i = 0; i < entries.size(); i++) {
                TextView e = entries.get(i);
                e.getCompoundDrawablesRelative()[0].setAlpha(i == chosen ? 255 : 0);
                e.setSelected(i == chosen);
            }
        }

        private void take() {
            if (!actions.isEmpty()) {
                actions.get(chosen).run();
            } else if (back != null) {
                back.run();
            }
        }

        /** A key for the menu: true when it took it. A press is taken at its release, and only when
         *  it began here (not the press that opened this). */
        boolean key(KeyEvent e) {
            int code = e.getKeyCode();
            boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
            switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (down) {
                    int step = code == KeyEvent.KEYCODE_DPAD_UP ? -1 : 1;
                    if (entries.size() > 1) {
                        choose((chosen + step + entries.size()) % entries.size());
                    } else if (scrolls != null) {
                        scrolls.smoothScrollBy(0, step * dp(context, 48));
                    }
                }
                return true;
            case KeyEvent.KEYCODE_BUTTON_L1:
            case KeyEvent.KEYCODE_BUTTON_R1:
            case KeyEvent.KEYCODE_PAGE_UP:
            case KeyEvent.KEYCODE_PAGE_DOWN:
                if (scrolls == null) return false;
                if (down) {
                    int page = Math.max(dp(context, 48), scrolls.getHeight() * 9 / 10);
                    boolean up = code == KeyEvent.KEYCODE_BUTTON_L1 || code == KeyEvent.KEYCODE_PAGE_UP;
                    scrolls.smoothScrollBy(0, up ? -page : page);
                }
                return true;
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_ESCAPE:
            case KeyEvent.KEYCODE_BACK:
                if (down) {
                    if (e.getRepeatCount() == 0) held = code;
                } else if (held == code && !e.isCanceled()) {
                    held = 0;
                    boolean goBack = code == KeyEvent.KEYCODE_BUTTON_B || code == KeyEvent.KEYCODE_ESCAPE
                                     || code == KeyEvent.KEYCODE_BACK;
                    if (!goBack) {
                        take();
                    } else if (back != null) {
                        back.run();
                    }
                }
                return true;
            default:
                return false;
            }
        }
    }

    /** What Back, B and Escape do on a message (message's back): nothing, or close it as no choice. */
    static final int BACK_NONE = -1;
    static final int BACK_CANCELS = -2;

    /** A message in the menu's window, over what is on the screen, with its choices (chosen: the one the
     *  pointer starts at). take is given the choice taken, or -1 when Back closed it (back: the choice
     *  Back takes, BACK_NONE or BACK_CANCELS), once, before the dialog is dismissed. The text scrolls
     *  when it is longer than the screen. */
    static Dialog message(Activity activity, CharSequence heading, CharSequence text, CharSequence[] choices,
                          int chosen, int back, IntConsumer take) {
        Dialog dialog = new Dialog(activity, android.R.style.Theme_Material_NoActionBar_Fullscreen);
        dialog.getWindow().setBackgroundDrawableResource(android.R.color.transparent);
        dialog.setCancelable(false);
        boolean[] done = {false};
        IntConsumer finish = i -> {
            if (done[0]) return;
            done[0] = true;
            take.accept(i);
            dialog.dismiss();
        };
        int screen = activity.getResources().getDisplayMetrics().widthPixels;
        int width = Math.min(dp(activity, 560), screen - dp(activity, 72));
        LinearLayout window = window(activity);
        if (heading != null) {
            TextView h = text(activity, heading, 18);
            h.setMaxWidth(width);
            h.setPadding(0, 0, 0, dp(activity, 8));
            window.addView(h);
        }
        ScrollView scroll = scroll(activity);
        TextView body = text(activity, text, 16);
        body.setMaxWidth(width);
        body.setLineSpacing(dp(activity, 2), 1f);
        body.setPaddingRelative(0, 0, dp(activity, 10), 0); // clear of the scroll bar
        scroll.addView(body);
        // Its own height, less when the window would be taller than the screen (the weight).
        window.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                                                             LinearLayout.LayoutParams.WRAP_CONTENT, 1f));
        Menu menu = new Menu(activity);
        for (int i = 0; i < choices.length; i++) {
            int at = i;
            menu.add(choices[i], () -> finish.accept(at));
        }
        menu.choose(chosen);
        menu.scrolls(scroll);
        if (back >= 0 && back < choices.length) {
            menu.back(() -> finish.accept(back));
        } else if (back == BACK_CANCELS || choices.length == 0) {
            menu.back(() -> finish.accept(-1));
        }
        if (choices.length > 0) {
            LinearLayout.LayoutParams at = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT,
                                                                         LinearLayout.LayoutParams.WRAP_CONTENT);
            at.topMargin = dp(activity, 12);
            window.addView(menu.view(), at);
        }
        FrameLayout backdrop = new FrameLayout(activity);
        int edge = dp(activity, 12);
        backdrop.setPadding(edge, edge, edge, edge);
        backdrop.addView(window, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                                                              FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.CENTER));
        dialog.setContentView(backdrop);
        dialog.setOnKeyListener((d, code, e) -> menu.key(e));
        dialog.show();
        WindowInsetsController bars = dialog.getWindow().getInsetsController();
        if (bars != null) {
            bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            bars.hide(WindowInsets.Type.systemBars());
        }
        return dialog;
    }
}
