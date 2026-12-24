package com.codemacro;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.content.ContextWrapper;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.FileWriter;
import java.lang.reflect.Field;
import java.lang.reflect.Modifier;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

public final class CodeMacroHost {
  static native void nativeRun(String name, String code);

  static native void nativeStop();

  static native void nativePause(boolean on);

  static native void nativeLog(String line);

  static native void nativeInputBlock(boolean on);

  static native void nativeScreenSize(int w, int h);

  static native void nativeGridState(boolean on);

  private static final Handler MAIN = new Handler(Looper.getMainLooper());

  private static ScriptStore store;
  private static String diagPath;
  private static String dataDirPath;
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
  private static GridOverlay grid;
  private static Activity gridActivity;
  private static boolean gridWanted;
  private static int gridTries;
  private static int gridColor = 0xFF3ED6A0;
  private static int gridSpacing = 100;
  private static int gridAlpha = 55;
  private static boolean blockOn;
  private static boolean captureReleased;
  private static boolean captureErrLogged;
  private static Activity sizeHookedFor;
  private static int lastW;
  private static int lastH;
  private static Logo logo;
  private static Activity logoActivity;
  private static boolean logoWanted;
  private static String logoIcon;
  private static int logoTries;

  private static final Runnable CAPTURE_TICK = new Runnable() {
    @Override
    public void run() {
      if (!blockOn) return;
      releaseCapture();
      MAIN.postDelayed(this, 300);
    }
  };

  private static final Runnable LOGO_RETRY = new Runnable() {
    @Override
    public void run() {
      refreshLogo();
    }
  };

  private CodeMacroHost() {
  }

  public static void init(String dataDir, String diag, int w, int h) {
    diagPath = diag;
    dataDirPath = dataDir;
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

  public static void setLogo(final boolean on, final String iconPath) {
    MAIN.post(new Runnable() {
      @Override
      public void run() {
        logoWanted = on;
        logoIcon = iconPath;
        logoTries = 0;
        refreshLogo();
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
        gridWanted = false;
        logoWanted = false;
        detach();
        detachGrid();
        detachLogo();
        syncBlock();
      }
    });
    if (store != null) store.flush();
  }

  public static void setGrid(final boolean on) {
    MAIN.post(new Runnable() {
      @Override
      public void run() {
        if (on) {
          gridWanted = true;
          gridTries = 0;
          showGridNow();
        } else {
          hideGridNow();
        }
      }
    });
  }

  public static void setGridStyle(final int argb, final int spacing, final int alphaPct) {
    gridColor = argb;
    gridSpacing = spacing;
    gridAlpha = alphaPct;
    MAIN.post(new Runnable() {
      @Override
      public void run() {
        if (grid != null) grid.setStyle(gridColor, gridSpacing, gridAlpha);
      }
    });
  }

  public static void mark(final float x, final float y) {
    MAIN.post(new Runnable() {
      @Override
      public void run() {
        if (grid != null && grid.getVisibility() == View.VISIBLE) grid.mark(x, y);
      }
    });
  }

  static void gridClosedByUser() {
    hideGridNow();
    try {
      nativeGridState(false);
    } catch (Throwable t) {
      log("grid state report failed", t);
    }
  }

  static void reportSize(int w, int h) {
    if (w <= 0 || h <= 0 || (w == lastW && h == lastH)) return;
    lastW = w;
    lastH = h;
    try {
      nativeScreenSize(w, h);
    } catch (Throwable t) {
      log("screen size report failed", t);
    }
  }

  private static void hookSize(final Activity a) {
    if (sizeHookedFor == a) return;
    sizeHookedFor = a;
    try {
      final View content = a.findViewById(android.R.id.content);
      if (content == null) return;
      reportSize(content.getWidth(), content.getHeight());
      content.addOnLayoutChangeListener(new View.OnLayoutChangeListener() {
        @Override
        public void onLayoutChange(View v, int l, int t, int r, int b, int ol, int ot, int or, int ob) {
          reportSize(r - l, b - t);
          if (logo != null) logo.clampInto();
        }
      });
    } catch (Throwable t) {
      log("size hook failed", t);
    }
  }

  private static void refreshLogo() {
    MAIN.removeCallbacks(LOGO_RETRY);
    final boolean editorShown = ui != null && wantVisible && ui.getVisibility() == View.VISIBLE;
    final boolean gridShown = grid != null && gridWanted && grid.getVisibility() == View.VISIBLE;
    if (!logoWanted || editorShown || gridShown) {
      if (logo != null) logo.setVisibility(View.GONE);
      return;
    }
    Activity a = findActivity();
    if (a == null) {
      logoTries++;
      if (logoTries < 60) MAIN.postDelayed(LOGO_RETRY, 700);
      return;
    }
    try {
      if (logo != null && logoActivity != a) detachLogo();
      if (logo == null) {
        logo = new Logo(a, logoIcon);
        a.addContentView(logo, new FrameLayout.LayoutParams(logo.size(), logo.size(), Gravity.TOP | Gravity.LEFT));
        logoActivity = a;
        log("logo attached to " + a.getClass().getName());
      }
      hookSize(a);
      logo.setVisibility(View.VISIBLE);
      logo.bringToFront();
    } catch (Throwable t) {
      log("could not attach the logo", t);
      logo = null;
      logoActivity = null;
    }
  }

  private static void detachLogo() {
    MAIN.removeCallbacks(LOGO_RETRY);
    if (logo == null) return;
    try {
      if (logo.getParent() instanceof ViewGroup) ((ViewGroup) logo.getParent()).removeView(logo);
    } catch (Throwable t) {
      log("logo detach failed", t);
    }
    logo = null;
    logoActivity = null;
  }

  private static float[] readLogoPos() {
    float[] f = {0.92f, 0.3f};
    try {
      if (dataDirPath == null) return f;
      File file = new File(dataDirPath, "logo_pos.txt");
      if (!file.isFile()) return f;
      BufferedReader r = new BufferedReader(new FileReader(file));
      try {
        String line = r.readLine();
        if (line != null) {
          String[] p = line.trim().split(" ");
          if (p.length >= 2) {
            f[0] = Math.max(0f, Math.min(1f, Float.parseFloat(p[0])));
            f[1] = Math.max(0f, Math.min(1f, Float.parseFloat(p[1])));
          }
        }
      } finally {
        r.close();
      }
    } catch (Throwable t) {
      log("logo position read failed", t);
    }
    return f;
  }

  private static void saveLogoPos(float fx, float fy) {
    try {
      if (dataDirPath == null) return;
      FileWriter w = new FileWriter(new File(dataDirPath, "logo_pos.txt"));
      try {
        w.write(fx + " " + fy);
      } finally {
        w.close();
      }
    } catch (Throwable t) {
      log("logo position save failed", t);
    }
  }

  private static final class Logo extends View {
    private static final int DP = 52;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path clip = new Path();
    private final float density;
    private final int slop;
    private Bitmap icon;
    private boolean placed;
    private boolean dragging;
    private float downX;
    private float downY;
    private float startX;
    private float startY;

    Logo(Context c, String iconPath) {
      super(c);
      density = c.getResources().getDisplayMetrics().density;
      slop = ViewConfiguration.get(c).getScaledTouchSlop();
      setClickable(true);
      loadIcon(iconPath);
    }

    int size() {
      return Math.round(DP * density);
    }

    private void loadIcon(String path) {
      if (path == null || path.length() == 0) return;
      try {
        Bitmap src = BitmapFactory.decodeFile(path);
        if (src == null) {
          log("logo icon could not be read, using the drawn logo: " + path);
          return;
        }
        int inner = size() - 2 * Math.round(4 * density);
        icon = Bitmap.createScaledBitmap(src, inner, inner, true);
      } catch (Throwable t) {
        log("logo icon failed, using the drawn logo", t);
      }
    }

    @Override
    protected void onMeasure(int wSpec, int hSpec) {
      setMeasuredDimension(size(), size());
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
      super.onLayout(changed, l, t, r, b);
      if (!placed) place();
    }

    private void place() {
      if (!(getParent() instanceof View)) return;
      View p = (View) getParent();
      int pw = p.getWidth() - getWidth();
      int ph = p.getHeight() - getHeight();
      if (pw <= 0 || ph <= 0) return;
      float[] f = readLogoPos();
      setX(f[0] * pw);
      setY(f[1] * ph);
      placed = true;
    }

    void clampInto() {
      if (!(getParent() instanceof View)) return;
      View p = (View) getParent();
      int pw = p.getWidth() - getWidth();
      int ph = p.getHeight() - getHeight();
      if (pw <= 0 || ph <= 0) return;
      setX(Math.max(0f, Math.min(getX(), pw)));
      setY(Math.max(0f, Math.min(getY(), ph)));
    }

    private void savePosition() {
      if (!(getParent() instanceof View)) return;
      View p = (View) getParent();
      int pw = p.getWidth() - getWidth();
      int ph = p.getHeight() - getHeight();
      if (pw <= 0 || ph <= 0) return;
      saveLogoPos(getX() / pw, getY() / ph);
    }

    @Override
    protected void onDraw(Canvas canvas) {
      float s = getWidth();
      float r = s / 2f;
      paint.setStyle(Paint.Style.FILL);
      paint.setColor(0xF01D2027);
      canvas.drawCircle(r, r, r, paint);
      if (icon != null) {
        float pad = 4 * density;
        clip.reset();
        clip.addCircle(r, r, r - pad, Path.Direction.CW);
        canvas.save();
        canvas.clipPath(clip);
        canvas.drawBitmap(icon, pad, pad, null);
        canvas.restore();
      } else {
        paint.setColor(0xFF3ED6A0);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(s * 0.34f);
        paint.setFakeBoldText(true);
        canvas.drawText("</>", r, r + s * 0.12f, paint);
        paint.setFakeBoldText(false);
      }
      paint.setStyle(Paint.Style.STROKE);
      paint.setStrokeWidth(2 * density);
      paint.setColor(0xFF3ED6A0);
      canvas.drawCircle(r, r, r - density, paint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
      switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
          downX = e.getRawX();
          downY = e.getRawY();
          startX = getX();
          startY = getY();
          dragging = false;
          if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
          return true;
        case MotionEvent.ACTION_MOVE:
          float dx = e.getRawX() - downX;
          float dy = e.getRawY() - downY;
          if (!dragging && Math.hypot(dx, dy) > slop) dragging = true;
          if (dragging) {
            setX(startX + dx);
            setY(startY + dy);
            clampInto();
          }
          return true;
        case MotionEvent.ACTION_UP:
          if (dragging) {
            dragging = false;
            savePosition();
          } else {
            performClick();
          }
          return true;
        case MotionEvent.ACTION_CANCEL:
          dragging = false;
          return true;
        default:
          return super.onTouchEvent(e);
      }
    }

    @Override
    public boolean performClick() {
      super.performClick();
      showNow();
      return true;
    }
  }

  private static void showGridNow() {
    if (!gridWanted) return;
    Activity a = findActivity();
    if (a == null) {
      gridTries++;
      if (gridTries == 4) toast("Code Macro cannot find the game window yet");
      if (gridTries < 60) {
        MAIN.postDelayed(new Runnable() {
          @Override
          public void run() {
            showGridNow();
          }
        }, 700);
      }
      return;
    }
    try {
      if (grid != null && gridActivity != a) detachGrid();
      if (grid == null) {
        grid = new GridOverlay(a);
        grid.setStyle(gridColor, gridSpacing, gridAlpha);
        a.addContentView(grid, new FrameLayout.LayoutParams(-1, -1));
        gridActivity = a;
        log("grid attached to " + a.getClass().getName());
      }
      hookSize(a);
      grid.setVisibility(View.VISIBLE);
      grid.bringToFront();
      if (ui != null && wantVisible && ui.getVisibility() == View.VISIBLE) ui.bringToFront();
    } catch (Throwable t) {
      log("could not attach the grid", t);
      toast("Code Macro could not show the grid, see diagnostic.txt in the mod folder");
      grid = null;
      gridActivity = null;
    }
    syncBlock();
    refreshLogo();
  }

  private static void hideGridNow() {
    gridWanted = false;
    if (grid != null) {
      try {
        grid.setVisibility(View.GONE);
      } catch (Throwable t) {
        log("grid hide failed", t);
      }
    }
    syncBlock();
    refreshLogo();
  }

  private static void detachGrid() {
    if (grid == null) return;
    try {
      if (grid.getParent() instanceof ViewGroup) ((ViewGroup) grid.getParent()).removeView(grid);
    } catch (Throwable t) {
      log("grid detach failed", t);
    }
    grid = null;
    gridActivity = null;
  }

  private static void syncBlock() {
    final boolean editorShown = ui != null && wantVisible && ui.getVisibility() == View.VISIBLE;
    final boolean gridShown = grid != null && gridWanted && grid.getVisibility() == View.VISIBLE;
    final boolean block = editorShown || gridShown;
    if (block == blockOn) return;
    blockOn = block;
    try {
      nativeInputBlock(block);
    } catch (Throwable t) {
      log("input block report failed", t);
    }
    MAIN.removeCallbacks(CAPTURE_TICK);
    if (block) {
      releaseCapture();
      MAIN.postDelayed(CAPTURE_TICK, 300);
    } else {
      restoreCapture();
    }
  }

  private static Activity captureActivity() {
    if (attachedTo != null) return attachedTo;
    if (gridActivity != null) return gridActivity;
    return resumed;
  }

  private static void releaseCapture() {
    try {
      Activity a = captureActivity();
      if (a == null) return;
      View d = a.getWindow().getDecorView();
      if (d.hasPointerCapture()) {
        d.releasePointerCapture();
        if (!captureReleased) log("released the game's pointer capture so the mouse can reach the overlay");
        captureReleased = true;
      }
    } catch (Throwable t) {
      if (!captureErrLogged) {
        captureErrLogged = true;
        log("pointer capture release failed", t);
      }
    }
  }

  private static void restoreCapture() {
    if (!captureReleased) return;
    captureReleased = false;
    try {
      Activity a = captureActivity();
      if (a == null) return;
      a.getWindow().getDecorView().requestPointerCapture();
      log("gave the pointer capture back to the game");
    } catch (Throwable t) {
      log("pointer capture restore failed", t);
    }
  }

  // The game uses Android text input (GameTextInput), so key events do not reach a soft-keyboard textbox.
  public static boolean imeType(String text) {
    return ime(text);
  }

  public static boolean imeSend() {
    return ime(null);
  }

  private static boolean ime(final String text) {
    final boolean[] done = {false};
    final AtomicBoolean claimed = new AtomicBoolean();
    final CountDownLatch latch = new CountDownLatch(1);
    MAIN.post(new Runnable() {
      @Override
      public void run() {
        try {
          if (claimed.compareAndSet(false, true)) done[0] = imeNow(text);
        } catch (Throwable t) {
          log("chat input failed", t);
        }
        latch.countDown();
      }
    });
    try {
      if (!latch.await(1500, TimeUnit.MILLISECONDS) && !claimed.compareAndSet(false, true)) latch.await();
    } catch (InterruptedException e) {
      Thread.currentThread().interrupt();
    }
    return done[0];
  }

  private static boolean imeNow(String text) {
    Activity a = findActivity();
    if (a == null || Build.VERSION.SDK_INT < 30) return false;
    View root = a.getWindow().getDecorView();
    View focus = root.findFocus();
    WindowInsets insets = root.getRootWindowInsets();
    boolean keyboard = insets != null && insets.isVisible(WindowInsets.Type.ime());
    if (focus == null || !keyboard) {
      log("chat input: key events (keyboard shown=" + keyboard + ", focus=" + (focus == null ? "none" : focus.getClass().getName()) + ")");
      return false;
    }
    for (Object v = focus; v instanceof View; v = ((View) v).getParent()) {
      if (v == ui) return false;
    }
    log("chat input: " + (text == null ? "send" : "text") + " via " + focus.getClass().getName());
    if (focus instanceof EditText) {
      EditText box = (EditText) focus;
      if (text != null) {
        int from = Math.max(0, Math.min(box.getSelectionStart(), box.getSelectionEnd()));
        int to = Math.max(from, Math.max(box.getSelectionStart(), box.getSelectionEnd()));
        box.getText().replace(from, to, text);
      } else {
        box.onEditorAction(editorAction(box.getImeOptions()));
      }
      return true;
    }
    EditorInfo info = new EditorInfo();
    InputConnection connection = focus.onCreateInputConnection(info);
    if (connection == null) return false;
    if (text != null) return connection.commitText(text, 1);
    return connection.performEditorAction(editorAction(info.imeOptions));
  }

  private static int editorAction(int options) {
    int action = options & EditorInfo.IME_MASK_ACTION;
    return action == EditorInfo.IME_ACTION_UNSPECIFIED || action == EditorInfo.IME_ACTION_NONE ? EditorInfo.IME_ACTION_DONE : action;
  }

  private static void showNow() {
    wantVisible = true;
    tries = 0;
    attachNow();
  }

  private static void hideNow() {
    wantVisible = false;
    if (ui != null) {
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
      syncBlock();
    }
    refreshLogo();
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
    syncBlock();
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
      hookSize(a);
      try {
        ui.setPointerIcon(PointerIcon.getSystemIcon(a, PointerIcon.TYPE_ARROW));
      } catch (Throwable ignored) {
      }
      ui.setVisibility(View.VISIBLE);
      ui.bringToFront();
    } catch (Throwable t) {
      log("could not attach the overlay", t);
      toast("Code Macro could not open its window, see diagnostic.txt in the mod folder");
      ui = null;
      attachedTo = null;
    }
    syncBlock();
    refreshLogo();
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
    public void onPause(boolean pause) {
      try {
        nativePause(pause);
      } catch (Throwable t) {
        log("pause failed", t);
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
          if (logoWanted && logo == null) refreshLogo();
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
          if (gridActivity == activity) {
            detachGrid();
            syncBlock();
          }
          if (logoActivity == activity) detachLogo();
          if (sizeHookedFor == activity) sizeHookedFor = null;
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
