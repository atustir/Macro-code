package com.codemacro;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.ContextWrapper;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.InputMethodManager;
import android.widget.Toast;

import java.io.File;
import java.io.FileWriter;
import java.lang.reflect.Field;
import java.lang.reflect.Modifier;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

public final class CodeMacroHost {
    static native void nativeRun(String name, String code);

    static native void nativeStop();

    static native void nativeLog(String line);

    private static final Handler MAIN = new Handler(Looper.getMainLooper());

    private static ScriptStore store;
    private static String diagPath;
    private static CodeMacroUI ui;
    private static Activity attachedTo;
    private static Activity resumed;
    private static int widthPct = 80;
    private static int heightPct = 90;
    private static boolean wantVisible;
    private static boolean lifecycleHooked;
    private static boolean loggedStrategy;
    private static int tries;
    private static String statusLabel = "Idle";
    private static boolean statusActive;

    private CodeMacroHost() {
    }

    public static void init(String dataDir, String diag, int w, int h) {
        diagPath = diag;
        widthPct = w;
        heightPct = h;
        store = new ScriptStore(new File(dataDir));
        log("host init, data dir " + dataDir);
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                hookLifecycle();
            }
        });
    }

    public static void toggle() {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                if (wantVisible && ui != null && ui.getVisibility() == View.VISIBLE) hideNow();
                else showNow();
            }
        });
    }

    public static void show() {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                showNow();
            }
        });
    }

    public static void hide() {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                hideNow();
            }
        });
    }

    public static void setSize(final int w, final int h) {
        widthPct = w;
        heightPct = h;
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                if (ui != null && attachedTo != null) {
                    try {
                        ui.setLayoutParams(CodeMacroUI.params(attachedTo, widthPct, heightPct));
                    } catch (Throwable t) {
                        log("setSize failed", t);
                    }
                }
            }
        });
    }

    public static void setStatus(final String label, final boolean active) {
        statusLabel = label;
        statusActive = active;
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                if (ui != null) ui.setStatus(label, active);
            }
        });
    }

    public static void toast(final String message) {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                try {
                    Context c = attachedTo != null ? attachedTo : resumed;
                    if (c != null) Toast.makeText(c, message, Toast.LENGTH_LONG).show();
                } catch (Throwable t) {
                    log("toast failed", t);
                }
            }
        });
    }

    public static void shutdown() {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                wantVisible = false;
                detach();
            }
        });
        if (store != null) store.flush();
    }

    private static void showNow() {
        wantVisible = true;
        tries = 0;
        attachNow();
    }

    private static void hideNow() {
        wantVisible = false;
        if (ui == null) return;
        try {
            ui.commitDraft();
            View focus = ui.findFocus();
            if (focus != null) {
                InputMethodManager imm = (InputMethodManager) ui.getContext().getSystemService(Context.INPUT_METHOD_SERVICE);
                if (imm != null) imm.hideSoftInputFromWindow(focus.getWindowToken(), 0);
            }
            ui.clearFocus();
            ui.setVisibility(View.GONE);
        } catch (Throwable t) {
            log("hide failed", t);
        }
    }

    private static void detach() {
        if (ui == null) return;
        try {
            ui.commitDraft();
            if (ui.getParent() instanceof ViewGroup) ((ViewGroup) ui.getParent()).removeView(ui);
        } catch (Throwable t) {
            log("detach failed", t);
        }
        ui = null;
        attachedTo = null;
    }

    private static void attachNow() {
        if (!wantVisible) return;
        Activity a = findActivity();
        if (a == null) {
            tries++;
            if (tries == 4) toast("Code Macro cannot find the game window yet");
            if (tries == 1 || tries % 10 == 0) log("no activity found yet, retry " + tries);
            if (tries < 60) {
                MAIN.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        attachNow();
                    }
                }, 700);
            } else {
                log("giving up looking for the activity");
            }
            return;
        }
        try {
            if (ui != null && attachedTo != a) detach();
            if (ui == null) {
                ui = new CodeMacroUI(a);
                ui.setListener(listener);
                List<CodeMacroUI.Script> list = new ArrayList<CodeMacroUI.Script>();
                store.flush();
                for (ScriptStore.Entry e : store.loadAll()) list.add(new CodeMacroUI.Script(e.name, e.code, e.modified));
                ui.setScripts(list);
                ScriptStore.Draft d = store.loadDraft();
                if (d != null) ui.restoreDraft(d.name, d.code, d.openName);
                ui.setStatus(statusLabel, statusActive);
                a.addContentView(ui, CodeMacroUI.params(a, widthPct, heightPct));
                attachedTo = a;
                log("overlay attached to " + a.getClass().getName());
            }
            ui.setVisibility(View.VISIBLE);
            ui.bringToFront();
        } catch (Throwable t) {
            log("could not attach the overlay", t);
            toast("Code Macro could not open its window, see CodeMacro_diagnostic.txt");
            ui = null;
            attachedTo = null;
        }
    }

    private static final CodeMacroUI.Listener listener = new CodeMacroUI.Listener() {
        @Override
        public void onSave(String name, String code) {
            if (store != null) store.save(name, code);
        }

        @Override
        public void onRun(String name, String code) {
            try {
                nativeRun(name, code);
            } catch (Throwable t) {
                log("run failed", t);
                if (ui != null) ui.setStatus("Error", false);
            }
        }

        @Override
        public void onStop() {
            try {
                nativeStop();
            } catch (Throwable t) {
                log("stop failed", t);
            }
        }

        @Override
        public void onDelete(String name) {
            if (store != null) store.delete(name);
        }

        @Override
        public void onClose() {
            hideNow();
        }

        @Override
        public void onEdited(String name, String code, String openName) {
            if (store != null) store.saveDraft(name, openName, code);
        }
    };

    private static void hookLifecycle() {
        if (lifecycleHooked) return;
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Application app = (Application) at.getMethod("currentApplication").invoke(null);
            if (app == null) {
                log("lifecycle: no Application yet");
                return;
            }
            app.registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
                @Override
                public void onActivityCreated(Activity activity, Bundle state) {
                }

                @Override
                public void onActivityStarted(Activity activity) {
                }

                @Override
                public void onActivityResumed(Activity activity) {
                    resumed = activity;
                }

                @Override
                public void onActivityPaused(Activity activity) {
                    try {
                        if (ui != null) ui.commitDraft();
                        if (store != null) store.flush();
                    } catch (Throwable t) {
                        log("pause save failed", t);
                    }
                }

                @Override
                public void onActivityStopped(Activity activity) {
                }

                @Override
                public void onActivitySaveInstanceState(Activity activity, Bundle state) {
                }

                @Override
                public void onActivityDestroyed(Activity activity) {
                    if (resumed == activity) resumed = null;
                    if (attachedTo == activity) detach();
                }
            });
            lifecycleHooked = true;
            log("lifecycle callbacks registered");
        } catch (Throwable t) {
            log("lifecycle hook failed", t);
        }
    }

    private static boolean usable(Activity a) {
        return a != null && !a.isFinishing() && !a.isDestroyed();
    }

    private static Activity unwrap(Context c) {
        for (int i = 0; i < 12 && c != null; i++) {
            if (c instanceof Activity) return (Activity) c;
            if (c instanceof ContextWrapper) c = ((ContextWrapper) c).getBaseContext();
            else break;
        }
        return null;
    }

    private static Activity findActivity() {
        if (!lifecycleHooked) hookLifecycle();
        if (usable(resumed)) return logStrategy("lifecycle", resumed);
        Activity a = null;
        try {
            Class<?> at = Class.forName("android.app.ActivityThread");
            Object cur = at.getMethod("currentActivityThread").invoke(null);
            Field f = at.getDeclaredField("mActivities");
            f.setAccessible(true);
            Object map = f.get(cur);
            Activity fallback = null;
            if (map instanceof Map) {
                for (Object rec : ((Map<?, ?>) map).values()) {
                    Field af = rec.getClass().getDeclaredField("activity");
                    af.setAccessible(true);
                    Activity act = (Activity) af.get(rec);
                    if (!usable(act)) continue;
                    boolean paused = false;
                    try {
                        Field pf = rec.getClass().getDeclaredField("paused");
                        pf.setAccessible(true);
                        paused = pf.getBoolean(rec);
                    } catch (Throwable ignored) {
                    }
                    if (!paused) {
                        a = act;
                        break;
                    }
                    if (fallback == null) fallback = act;
                }
                if (a == null) a = fallback;
            }
        } catch (Throwable t) {
            if (!loggedStrategy) log("strategy ActivityThread failed", t);
        }
        if (a != null) return logStrategy("ActivityThread.mActivities", a);
        try {
            Class<?> wmg = Class.forName("android.view.WindowManagerGlobal");
            Object inst = wmg.getMethod("getInstance").invoke(null);
            Field vf = wmg.getDeclaredField("mViews");
            vf.setAccessible(true);
            Object views = vf.get(inst);
            if (views instanceof List) {
                List<?> list = (List<?>) views;
                for (int i = list.size() - 1; i >= 0 && a == null; i--) {
                    Object v = list.get(i);
                    if (v instanceof View) {
                        Activity act = unwrap(((View) v).getContext());
                        if (usable(act)) a = act;
                    }
                }
            }
        } catch (Throwable t) {
            if (!loggedStrategy) log("strategy WindowManagerGlobal failed", t);
        }
        if (a != null) return logStrategy("WindowManagerGlobal.mViews", a);
        try {
            ClassLoader[] loaders = {Thread.currentThread().getContextClassLoader(), CodeMacroHost.class.getClassLoader()};
            for (ClassLoader cl : loaders) {
                if (cl == null || a != null) continue;
                try {
                    Class<?> mc = Class.forName("com.mojang.minecraftpe.MainActivity", false, cl);
                    for (Field fld : mc.getDeclaredFields()) {
                        if (!Modifier.isStatic(fld.getModifiers()) || !Activity.class.isAssignableFrom(fld.getType())) continue;
                        fld.setAccessible(true);
                        Object v = fld.get(null);
                        if (v instanceof Activity && usable((Activity) v)) {
                            a = (Activity) v;
                            break;
                        }
                    }
                } catch (Throwable inner) {
                    if (!loggedStrategy) log("strategy MainActivity static failed (" + cl.getClass().getName() + ")", inner);
                }
            }
        } catch (Throwable t) {
            if (!loggedStrategy) log("strategy MainActivity failed", t);
        }
        if (a != null) return logStrategy("MainActivity static field", a);
        loggedStrategy = true;
        return null;
    }

    private static Activity logStrategy(String how, Activity a) {
        if (!loggedStrategy || attachedTo != a) log("activity found via " + how + ": " + a.getClass().getName());
        loggedStrategy = true;
        return a;
    }

    static void log(String s, Throwable t) {
        StringBuilder sb = new StringBuilder(s).append(": ").append(t);
        StackTraceElement[] st = t.getStackTrace();
        for (int i = 0; i < st.length && i < 4; i++) sb.append(" | ").append(st[i]);
        log(sb.toString());
    }

    static void log(String s) {
        try {
            nativeLog(s);
        } catch (Throwable t) {
            try {
                if (diagPath != null) {
                    FileWriter w = new FileWriter(diagPath, true);
                    w.write("java: " + s + "\n");
                    w.close();
                }
            } catch (Throwable ignored) {
            }
        }
    }
}
