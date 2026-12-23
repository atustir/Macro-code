package com.codemacro;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.GradientDrawable;
import android.text.Editable;
import android.text.InputFilter;
import android.text.InputType;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.text.format.DateUtils;
import android.text.style.ForegroundColorSpan;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

public final class CodeMacroUI extends LinearLayout {
    public interface Listener {
        void onSave(String name, String code);
        void onRun(String name, String code);
        void onStop();
        void onPause(boolean pause);
        void onDelete(String name);
        void onClose();
        void onEdited(String name, String code, String openName);
    }

    public static final class Script {
        public final String name;
        public final String code;
        public final long modified;

        public Script(String name, String code, long modified) {
            this.name = name;
            this.code = code;
            this.modified = modified;
        }
    }

    private static final int PANEL = Color.parseColor("#1D2027");
    private static final int CARD = Color.parseColor("#252A33");
    private static final int CARD_ON = Color.parseColor("#2E343F");
    private static final int DEEP = Color.parseColor("#171A20");
    private static final int OUTLINE = Color.parseColor("#0F1217");
    private static final int TEXT = Color.parseColor("#EDEFF3");
    private static final int DIM = Color.parseColor("#8B93A1");
    private static final int MUTED = Color.parseColor("#566070");
    private static final int GREEN = Color.parseColor("#3ED6A0");
    private static final int ON_GREEN = Color.parseColor("#0F2A20");
    private static final int RED = Color.parseColor("#F07178");

    private static final int[] PALETTE = {
            TEXT,
            Color.parseColor("#C586C0"),
            Color.parseColor("#4FC1FF"),
            Color.parseColor("#CE9178"),
            Color.parseColor("#B5CEA8"),
            Color.parseColor("#6A9955"),
            DIM,
            Color.parseColor("#569CD6")
    };

    private static final class CodeSpan extends ForegroundColorSpan {
        CodeSpan(int color) {
            super(color);
        }
    }

    private static final class Glyph extends View {
        static final int CODE = 0;
        static final int CLOSE = 1;
        static final int PLAY = 2;
        static final int STOP = 3;
        static final int MORE = 4;
        static final int SEARCH = 5;
        static final int PAUSE = 6;

        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Path path = new Path();
        private final RectF rect = new RectF();
        private int type;

        Glyph(Context ctx, int type, int color) {
            super(ctx);
            this.type = type;
            paint.setColor(color);
            paint.setStrokeCap(Paint.Cap.ROUND);
            paint.setStrokeJoin(Paint.Join.ROUND);
        }

        void set(int type, int color) {
            this.type = type;
            paint.setColor(color);
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float cx = getWidth() / 2f;
            float cy = getHeight() / 2f;
            float u = Math.min(getWidth(), getHeight()) / 24f;
            path.reset();
            if (type == PLAY) {
                paint.setStyle(Paint.Style.FILL);
                path.moveTo(cx - 4f * u, cy - 6.5f * u);
                path.lineTo(cx - 4f * u, cy + 6.5f * u);
                path.lineTo(cx + 6.5f * u, cy);
                path.close();
                c.drawPath(path, paint);
            } else if (type == STOP) {
                paint.setStyle(Paint.Style.FILL);
                rect.set(cx - 5f * u, cy - 5f * u, cx + 5f * u, cy + 5f * u);
                c.drawRoundRect(rect, 2f * u, 2f * u, paint);
            } else if (type == PAUSE) {
                paint.setStyle(Paint.Style.FILL);
                rect.set(cx - 5f * u, cy - 6f * u, cx - 1.5f * u, cy + 6f * u);
                c.drawRoundRect(rect, u, u, paint);
                rect.set(cx + 1.5f * u, cy - 6f * u, cx + 5f * u, cy + 6f * u);
                c.drawRoundRect(rect, u, u, paint);
            } else if (type == MORE) {
                paint.setStyle(Paint.Style.FILL);
                c.drawCircle(cx, cy - 6f * u, 1.9f * u, paint);
                c.drawCircle(cx, cy, 1.9f * u, paint);
                c.drawCircle(cx, cy + 6f * u, 1.9f * u, paint);
            } else if (type == SEARCH) {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f * u);
                c.drawCircle(cx - 1.5f * u, cy - 1.5f * u, 6f * u, paint);
                c.drawLine(cx + 2.8f * u, cy + 2.8f * u, cx + 8f * u, cy + 8f * u, paint);
            } else if (type == CLOSE) {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f * u);
                path.moveTo(cx - 5f * u, cy - 5f * u);
                path.lineTo(cx + 5f * u, cy + 5f * u);
                path.moveTo(cx + 5f * u, cy - 5f * u);
                path.lineTo(cx - 5f * u, cy + 5f * u);
                c.drawPath(path, paint);
            } else {
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(2f * u);
                path.moveTo(cx - 3.5f * u, cy - 5f * u);
                path.lineTo(cx - 8.5f * u, cy);
                path.lineTo(cx - 3.5f * u, cy + 5f * u);
                path.moveTo(cx + 3.5f * u, cy - 5f * u);
                path.lineTo(cx + 8.5f * u, cy);
                path.lineTo(cx + 3.5f * u, cy + 5f * u);
                path.moveTo(cx + 1.5f * u, cy - 6f * u);
                path.lineTo(cx - 1.5f * u, cy + 6f * u);
                c.drawPath(path, paint);
            }
        }
    }

    private final float density;
    private final EditText nameView;
    private final TextView gutter;
    private final EditText editor;
    private final View editPage;
    private final View listPage;
    private final View actionGroup;
    private final List<Script> scripts = new ArrayList<>();
    private final LinearLayout listHolder;
    private final EditText search;
    private String openName;
    private String statusLabel = "Idle";
    private boolean statusActive;
    private static final int IDLE = 0, RUNNING = 1, PAUSED = 2;
    private int runState = IDLE;
    private FrameLayout runButton, pauseButton;
    private Glyph runGlyph, pauseGlyph;
    private final LinearLayout tabList;
    private final LinearLayout tabEdit;
    private final View statusDot;
    private final TextView statusText;
    private Listener listener;

    public static FrameLayout.LayoutParams params(Context ctx, int widthPct, int heightPct) {
        DisplayMetrics m = ctx.getResources().getDisplayMetrics();
        int w = Math.round(m.widthPixels * Math.max(30, Math.min(100, widthPct)) / 100f);
        int h = Math.round(m.heightPixels * Math.max(30, Math.min(100, heightPct)) / 100f);
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(w, h);
        p.gravity = Gravity.CENTER;
        return p;
    }

    private final Runnable autosave = new Runnable() {
        @Override
        public void run() {
            commitDraft();
        }
    };

    public CodeMacroUI(Context ctx) {
        super(ctx);
        density = ctx.getResources().getDisplayMetrics().density;
        setOrientation(VERTICAL);
        setBackground(round(PANEL, 20, OUTLINE));
        setClickable(true);
        setPadding(dp(18), dp(18), dp(18), dp(18));

        FrameLayout iconBox = new FrameLayout(ctx);
        iconBox.setBackground(round(GREEN, 11, 0));
        FrameLayout.LayoutParams gp = new FrameLayout.LayoutParams(dp(24), dp(24));
        gp.gravity = Gravity.CENTER;
        iconBox.addView(new Glyph(ctx, Glyph.CODE, ON_GREEN), gp);

        nameView = new EditText(ctx);
        nameView.setText("Untitled");
        nameView.setHint("Name your macro");
        nameView.setHintTextColor(MUTED);
        nameView.setTextColor(TEXT);
        nameView.setTextSize(TypedValue.COMPLEX_UNIT_SP, 19);
        nameView.setTypeface(Typeface.DEFAULT_BOLD);
        nameView.setSingleLine(true);
        nameView.setSelectAllOnFocus(true);
        nameView.setImeOptions(EditorInfo.IME_ACTION_DONE);
        nameView.setBackground(null);
        nameView.setPadding(0, 0, 0, 0);
        nameView.setFilters(new InputFilter[]{new InputFilter() {
            @Override
            public CharSequence filter(CharSequence src, int start, int end, android.text.Spanned dest, int dstart, int dend) {
                String next = dest.subSequence(0, dstart).toString() + src.subSequence(start, end) + dest.subSequence(dend, dest.length());
                return ScriptStore.encode(next).length() > ScriptStore.MAX_ENCODED ? "" : null;
            }
        }});
        nameView.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
            }

            @Override
            public void afterTextChanged(Editable e) {
                scheduleAutosave();
            }
        });
        TextView sub = text(ctx, "SCRIPT EDITOR", 11, DIM, false);
        LinearLayout titles = new LinearLayout(ctx);
        titles.setOrientation(VERTICAL);
        titles.addView(nameView, new LayoutParams(-1, -2));
        titles.addView(sub, new LayoutParams(-2, -2));

        statusDot = new View(ctx);
        statusText = text(ctx, "Idle", 13, DIM, false);
        LinearLayout status = new LinearLayout(ctx);
        status.setOrientation(HORIZONTAL);
        status.setGravity(Gravity.CENTER_VERTICAL);
        status.setPadding(dp(14), 0, dp(16), 0);
        status.setBackground(round(DEEP, 18, OUTLINE));
        status.addView(statusDot, new LayoutParams(dp(9), dp(9)));
        LayoutParams stp = new LayoutParams(-2, -2);
        stp.leftMargin = dp(8);
        status.addView(statusText, stp);
        setStatus("Idle", false);

        Glyph close = new Glyph(ctx, Glyph.CLOSE, DIM);
        close.setOnClickListener(v -> {
            if (listener != null) listener.onClose();
        });
        feedback(close);

        LinearLayout header = new LinearLayout(ctx);
        header.setOrientation(HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.addView(iconBox, new LayoutParams(dp(40), dp(40)));
        LayoutParams tp = new LayoutParams(0, -2, 1f);
        tp.leftMargin = dp(12);
        header.addView(titles, tp);
        header.addView(status, new LayoutParams(-2, dp(36)));
        LayoutParams cp = new LayoutParams(dp(40), dp(40));
        cp.leftMargin = dp(6);
        header.addView(close, cp);
        addView(header, new LayoutParams(-1, -2));

        tabList = pill(ctx, "Scripts");
        tabEdit = pill(ctx, "Edit code");

        TextView save = text(ctx, "Save", 15, TEXT, true);
        save.setGravity(Gravity.CENTER);
        save.setBackground(round(CARD_ON, 24, OUTLINE));
        save.setOnClickListener(v -> saveCurrent());
        feedback(save);

        pauseButton = new FrameLayout(ctx);
        FrameLayout.LayoutParams sg = new FrameLayout.LayoutParams(dp(24), dp(24));
        sg.gravity = Gravity.CENTER;
        pauseGlyph = new Glyph(ctx, Glyph.PAUSE, TEXT);
        pauseButton.addView(pauseGlyph, sg);
        pauseButton.setOnClickListener(v -> {
            if (runState == IDLE) return;
            boolean pause = runState == RUNNING;
            setStatus(pause ? "Paused" : "Running", true);
            if (listener != null) listener.onPause(pause);
        });
        feedback(pauseButton);

        runButton = new FrameLayout(ctx);
        FrameLayout.LayoutParams rg = new FrameLayout.LayoutParams(dp(28), dp(28));
        rg.gravity = Gravity.CENTER;
        runGlyph = new Glyph(ctx, Glyph.PLAY, ON_GREEN);
        runButton.addView(runGlyph, rg);
        runButton.setOnClickListener(v -> {
            if (runState == RUNNING) {
                setStatus("Idle", false);
                if (listener != null) listener.onStop();
            } else if (runState == PAUSED) {
                setStatus("Running", true);
                if (listener != null) listener.onPause(false);
            } else {
                setStatus("Running", true);
                commitDraft();
                if (listener != null) listener.onRun(currentName(), getCode());
            }
        });
        feedback(runButton);
        updateControls();

        LinearLayout actions = new LinearLayout(ctx);
        actions.setOrientation(HORIZONTAL);
        actions.setGravity(Gravity.CENTER_VERTICAL);
        actions.addView(save, new LayoutParams(dp(100), dp(48)));
        LayoutParams stopP = new LayoutParams(dp(48), dp(48));
        stopP.leftMargin = dp(10);
        actions.addView(pauseButton, stopP);
        LayoutParams runP = new LayoutParams(dp(58), dp(58));
        runP.leftMargin = dp(10);
        actions.addView(runButton, runP);
        actionGroup = actions;

        LinearLayout bar = new LinearLayout(ctx);
        bar.setOrientation(HORIZONTAL);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.addView(tabList, new LayoutParams(dp(150), dp(48)));
        LayoutParams t2 = new LayoutParams(dp(150), dp(48));
        t2.leftMargin = dp(10);
        bar.addView(tabEdit, t2);
        bar.addView(new View(ctx), new LayoutParams(0, 1, 1f));
        bar.addView(actions, new LayoutParams(-2, -2));
        LayoutParams barP = new LayoutParams(-1, -2);
        barP.topMargin = dp(16);
        addView(bar, barP);

        FrameLayout body = new FrameLayout(ctx);
        LayoutParams bodyP = new LayoutParams(-1, 0, 1f);
        bodyP.topMargin = dp(14);
        addView(body, bodyP);

        gutter = new TextView(ctx);
        gutter.setTypeface(Typeface.MONOSPACE);
        gutter.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        gutter.setTextColor(MUTED);
        gutter.setGravity(Gravity.END);
        gutter.setMinWidth(dp(24));
        gutter.setText("1");

        editor = new EditText(ctx);
        editor.setBackgroundColor(Color.TRANSPARENT);
        editor.setTypeface(Typeface.MONOSPACE);
        editor.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        editor.setTextColor(PALETTE[0]);
        editor.setHintTextColor(MUTED);
        editor.setHint("Type your code here");
        editor.setGravity(Gravity.TOP | Gravity.START);
        editor.setPadding(dp(14), 0, 0, 0);
        editor.setInputType(InputType.TYPE_CLASS_TEXT
                | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        editor.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
            }

            @Override
            public void afterTextChanged(Editable e) {
                applyHighlight(e);
                updateGutter(e);
                scheduleAutosave();
            }
        });

        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(HORIZONTAL);
        row.addView(gutter, new LayoutParams(-2, -1));
        row.addView(editor, new LayoutParams(0, -1, 1f));

        ScrollView scroll = new ScrollView(ctx);
        scroll.setFillViewport(true);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setPadding(dp(18), dp(16), dp(18), dp(16));
        scroll.setClipToPadding(false);
        scroll.addView(row, new FrameLayout.LayoutParams(-1, -2));
        scroll.setBackground(round(DEEP, 16, OUTLINE));
        editPage = scroll;

        search = new EditText(ctx);
        search.setHint("Search scripts");
        search.setHintTextColor(MUTED);
        search.setTextColor(TEXT);
        search.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        search.setSingleLine(true);
        search.setBackground(null);
        search.setPadding(0, 0, 0, 0);
        search.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
            }

            @Override
            public void afterTextChanged(Editable e) {
                refreshList();
            }
        });

        LinearLayout searchBox = new LinearLayout(ctx);
        searchBox.setOrientation(HORIZONTAL);
        searchBox.setGravity(Gravity.CENTER_VERTICAL);
        searchBox.setPadding(dp(16), 0, dp(16), 0);
        searchBox.setBackground(round(DEEP, 24, OUTLINE));
        searchBox.addView(new Glyph(ctx, Glyph.SEARCH, DIM), new LayoutParams(dp(22), dp(22)));
        LayoutParams seP = new LayoutParams(0, -1, 1f);
        seP.leftMargin = dp(10);
        searchBox.addView(search, seP);

        TextView fresh = text(ctx, "New code", 15, ON_GREEN, true);
        fresh.setGravity(Gravity.CENTER);
        fresh.setBackground(round(GREEN, 24, 0));
        fresh.setOnClickListener(v -> newScript());
        feedback(fresh);

        LinearLayout top = new LinearLayout(ctx);
        top.setOrientation(HORIZONTAL);
        top.addView(searchBox, new LayoutParams(0, dp(48), 1f));
        LayoutParams fp = new LayoutParams(dp(130), dp(48));
        fp.leftMargin = dp(10);
        top.addView(fresh, fp);

        listHolder = new LinearLayout(ctx);
        listHolder.setOrientation(VERTICAL);
        ScrollView listScroll = new ScrollView(ctx);
        listScroll.setFillViewport(true);
        listScroll.setVerticalScrollBarEnabled(false);
        listScroll.setPadding(dp(8), dp(8), dp(8), dp(8));
        listScroll.setClipToPadding(false);
        listScroll.addView(listHolder, new FrameLayout.LayoutParams(-1, -2));
        listScroll.setBackground(round(DEEP, 16, OUTLINE));

        LinearLayout page = new LinearLayout(ctx);
        page.setOrientation(VERTICAL);
        page.addView(top, new LayoutParams(-1, -2));
        LayoutParams lsP = new LayoutParams(-1, 0, 1f);
        lsP.topMargin = dp(10);
        page.addView(listScroll, lsP);
        listPage = page;

        body.addView(listPage, new FrameLayout.LayoutParams(-1, -1));
        body.addView(editPage, new FrameLayout.LayoutParams(-1, -1));

        tabList.setOnClickListener(v -> showPage(false));
        tabEdit.setOnClickListener(v -> showPage(true));
        feedback(tabList);
        feedback(tabEdit);
        setActive(tabEdit, true);
        setActive(tabList, false);
        listPage.setVisibility(GONE);
        refreshList();
    }

    private String currentName() {
        String n = getCodeName().trim();
        return n.isEmpty() ? "Untitled" : n;
    }

    private void scheduleAutosave() {
        removeCallbacks(autosave);
        postDelayed(autosave, 600);
    }

    public String getOpenName() {
        return openName;
    }

    public boolean isTyping() {
        return nameView.hasFocus() || editor.hasFocus() || search.hasFocus();
    }

    public void restoreDraft(String name, String code, String open) {
        openName = (open != null && exists(open)) ? open : null;
        nameView.setText(name == null || name.isEmpty() ? "Untitled" : name);
        editor.setText(code == null ? "" : code);
        showPage(true);
    }

    public void commitDraft() {
        removeCallbacks(autosave);
        String n = currentName();
        String c = getCode();
        if (listener != null) listener.onEdited(n, c, openName);
        if (openName == null && c.isEmpty()) return;
        if (openName == null && exists(n)) {
            String base = n;
            int i = 2;
            while (exists(n)) n = base + " " + i++;
            nameView.setText(n);
        } else if (!n.equals(openName) && exists(n)) {
            return;
        }
        if (openName != null) {
            for (Script s : scripts) {
                if (s.name.equals(openName) && s.name.equals(n) && s.code.equals(c)) return;
            }
        }
        String old = openName;
        if (old != null && !old.equals(n)) removeByName(old);
        removeByName(n);
        scripts.add(0, new Script(n, c, System.currentTimeMillis()));
        openName = n;
        refreshList();
        if (listener != null) {
            listener.onSave(n, c);
            if (old != null && !old.equals(n)) listener.onDelete(old);
            listener.onEdited(n, c, n);
        }
    }

    @Override
    protected void onDetachedFromWindow() {
        commitDraft();
        super.onDetachedFromWindow();
    }

    public void setListener(Listener l) {
        listener = l;
    }

    public void setCodeName(String name) {
        nameView.setText(name);
    }

    public String getCodeName() {
        return nameView.getText().toString();
    }

    public String getCode() {
        return editor.getText().toString();
    }

    public void setCode(String code) {
        editor.setText(code);
    }

    public void setStatus(String label, boolean active) {
        statusLabel = label;
        statusActive = active;
        statusText.setText(label);
        statusText.setTextColor(active ? GREEN : DIM);
        statusDot.setBackground(circle(active ? GREEN : MUTED, 0));
        if ("Running".equals(label)) runState = RUNNING;
        else if ("Paused".equals(label)) runState = PAUSED;
        else if (!"Saved".equals(label)) runState = IDLE;
        updateControls();
    }

    private void updateControls() {
        if (runButton == null) return;
        boolean running = runState == RUNNING;
        boolean paused = runState == PAUSED;
        runGlyph.set(running ? Glyph.STOP : Glyph.PLAY, ON_GREEN);
        runButton.setBackground(circle(running ? RED : GREEN, 0));
        pauseGlyph.set(Glyph.PAUSE, paused ? ON_GREEN : TEXT);
        pauseButton.setBackground(circle(paused ? GREEN : CARD_ON, OUTLINE));
        pauseGlyph.setAlpha(runState == IDLE ? 0.35f : 1f);
    }

    public void setScripts(List<Script> list) {
        scripts.clear();
        scripts.addAll(list);
        Collections.sort(scripts, (a, b) -> Long.compare(b.modified, a.modified));
        refreshList();
    }

    private void newScript() {
        openName = null;
        nameView.setText("Untitled");
        editor.setText("");
        showPage(true);
    }

    private void loadScript(Script s) {
        openName = s.name;
        nameView.setText(s.name);
        editor.setText(s.code);
        showPage(true);
    }

    private void runScript(Script s) {
        setStatus("Running", true);
        if (listener != null) listener.onRun(s.name, s.code);
    }

    private void saveCurrent() {
        String n = getCodeName().trim();
        if (n.isEmpty()) n = "Untitled";
        String c = getCode();
        String old = openName;
        if (old != null && !old.equals(n)) removeByName(old);
        removeByName(n);
        scripts.add(0, new Script(n, c, System.currentTimeMillis()));
        openName = n;
        nameView.setText(n);
        refreshList();
        if (listener != null) {
            listener.onSave(n, c);
            if (old != null && !old.equals(n)) listener.onDelete(old);
            listener.onEdited(n, c, n);
        }
        boolean wasSaved = "Saved".equals(statusLabel);
        String back = wasSaved ? "Idle" : statusLabel;
        boolean backOn = wasSaved ? false : statusActive;
        setStatus("Saved", true);
        postDelayed(() -> {
            if ("Saved".equals(statusLabel)) setStatus(back, backOn);
        }, 1500);
    }

    private void duplicateScript(Script s) {
        String base = s.name + " copy";
        String n = base;
        int i = 2;
        while (exists(n)) n = base + " " + i++;
        scripts.add(0, new Script(n, s.code, System.currentTimeMillis()));
        refreshList();
        if (listener != null) listener.onSave(n, s.code);
    }

    private void deleteScript(Script s) {
        removeByName(s.name);
        boolean wasOpen = s.name.equals(openName);
        if (wasOpen) {
            openName = null;
            nameView.setText("Untitled");
            editor.setText("");
        }
        refreshList();
        if (listener != null) listener.onDelete(s.name);
        if (wasOpen) commitDraft();
    }

    private boolean exists(String n) {
        for (Script s : scripts) if (s.name.equals(n)) return true;
        return false;
    }

    private void removeByName(String n) {
        for (int i = scripts.size() - 1; i >= 0; i--) {
            if (scripts.get(i).name.equals(n)) scripts.remove(i);
        }
    }

    private void refreshList() {
        Context ctx = getContext();
        listHolder.removeAllViews();
        String q = search.getText().toString().trim().toLowerCase();
        int shown = 0;
        for (Script s : scripts) {
            if (!q.isEmpty() && !s.name.toLowerCase().contains(q)) continue;
            LayoutParams rp = new LayoutParams(-1, -2);
            rp.bottomMargin = dp(4);
            listHolder.addView(buildRow(s, s.name.equals(openName)), rp);
            shown++;
        }
        listHolder.setGravity(shown == 0 ? Gravity.CENTER : Gravity.TOP);
        if (shown == 0) {
            boolean none = scripts.isEmpty();
            TextView a = text(ctx, none ? "No saved codes yet" : "No codes match your search", 16, TEXT, true);
            TextView b = text(ctx, none ? "Write some code, then tap Save to keep it here." : "Try another name.", 13, DIM, false);
            a.setGravity(Gravity.CENTER);
            b.setGravity(Gravity.CENTER);
            listHolder.addView(a, new LayoutParams(-1, -2));
            LayoutParams bp = new LayoutParams(-1, -2);
            bp.topMargin = dp(6);
            listHolder.addView(b, bp);
        }
    }

    private View buildRow(Script s, boolean active) {
        Context ctx = getContext();
        LinearLayout row = new LinearLayout(ctx);
        row.setOrientation(HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(12), dp(8), dp(6), dp(8));
        if (active) row.setBackground(round(CARD_ON, 14, 0));

        FrameLayout icon = new FrameLayout(ctx);
        icon.setBackground(round(active ? GREEN : CARD, 12, active ? 0 : OUTLINE));
        FrameLayout.LayoutParams ig = new FrameLayout.LayoutParams(dp(22), dp(22));
        ig.gravity = Gravity.CENTER;
        icon.addView(new Glyph(ctx, Glyph.CODE, active ? ON_GREEN : GREEN), ig);
        row.addView(icon, new LayoutParams(dp(46), dp(46)));

        TextView name = text(ctx, s.name, 16, active ? GREEN : TEXT, true);
        name.setSingleLine(true);
        name.setEllipsize(TextUtils.TruncateAt.END);
        TextView meta = text(ctx, describe(s), 12, DIM, false);
        LinearLayout col = new LinearLayout(ctx);
        col.setOrientation(VERTICAL);
        col.addView(name, new LayoutParams(-1, -2));
        col.addView(meta, new LayoutParams(-1, -2));
        LayoutParams cp = new LayoutParams(0, -2, 1f);
        cp.leftMargin = dp(12);
        row.addView(col, cp);

        FrameLayout play = new FrameLayout(ctx);
        play.setBackground(circle(CARD, OUTLINE));
        FrameLayout.LayoutParams pg = new FrameLayout.LayoutParams(dp(20), dp(20));
        pg.gravity = Gravity.CENTER;
        play.addView(new Glyph(ctx, Glyph.PLAY, GREEN), pg);
        play.setOnClickListener(v -> runScript(s));
        feedback(play);
        row.addView(play, new LayoutParams(dp(42), dp(42)));

        FrameLayout more = new FrameLayout(ctx);
        FrameLayout.LayoutParams mg = new FrameLayout.LayoutParams(dp(22), dp(22));
        mg.gravity = Gravity.CENTER;
        more.addView(new Glyph(ctx, Glyph.MORE, DIM), mg);
        more.setOnClickListener(v -> showMenu(v, s));
        feedback(more);
        LayoutParams moreP = new LayoutParams(dp(42), dp(42));
        moreP.leftMargin = dp(2);
        row.addView(more, moreP);

        row.setOnClickListener(v -> loadScript(s));
        feedback(row);
        return row;
    }

    private String describe(Script s) {
        int lines = 1;
        for (int i = 0; i < s.code.length(); i++) if (s.code.charAt(i) == '\n') lines++;
        long now = System.currentTimeMillis();
        CharSequence when = now - s.modified < 60000L
                ? "just now"
                : DateUtils.getRelativeTimeSpanString(s.modified, now, DateUtils.MINUTE_IN_MILLIS);
        return lines + (lines == 1 ? " line" : " lines") + "  -  " + when;
    }

    private void showMenu(View anchor, Script s) {
        Context ctx = getContext();
        LinearLayout menu = new LinearLayout(ctx);
        menu.setOrientation(VERTICAL);
        menu.setPadding(dp(6), dp(6), dp(6), dp(6));
        menu.setBackground(round(CARD_ON, 14, OUTLINE));
        PopupWindow pw = new PopupWindow(menu, dp(160), -2, true);
        pw.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        pw.setOutsideTouchable(true);
        pw.setElevation(dp(8));
        menu.addView(menuItem(ctx, "Open", TEXT, () -> {
            pw.dismiss();
            loadScript(s);
        }), new LayoutParams(-1, dp(44)));
        menu.addView(menuItem(ctx, "Duplicate", TEXT, () -> {
            pw.dismiss();
            duplicateScript(s);
        }), new LayoutParams(-1, dp(44)));
        menu.addView(menuItem(ctx, "Delete", RED, () -> {
            pw.dismiss();
            deleteScript(s);
        }), new LayoutParams(-1, dp(44)));
        pw.showAsDropDown(anchor, anchor.getWidth() - dp(160), 0);
    }

    private TextView menuItem(Context ctx, String label, int color, Runnable action) {
        TextView t = text(ctx, label, 15, color, false);
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setPadding(dp(14), 0, dp(14), 0);
        t.setOnClickListener(v -> action.run());
        feedback(t);
        return t;
    }

    private LinearLayout pill(Context ctx, String label) {
        LinearLayout p = new LinearLayout(ctx);
        p.setOrientation(HORIZONTAL);
        p.setGravity(Gravity.CENTER);
        View dot = new View(ctx);
        p.addView(dot, new LayoutParams(dp(9), dp(9)));
        TextView t = text(ctx, label, 15, DIM, false);
        LayoutParams lp = new LayoutParams(-2, -2);
        lp.leftMargin = dp(9);
        p.addView(t, lp);
        return p;
    }

    private void setActive(LinearLayout pill, boolean on) {
        pill.setBackground(round(on ? CARD_ON : CARD, 24, OUTLINE));
        pill.getChildAt(0).setBackground(circle(on ? GREEN : MUTED, 0));
        TextView t = (TextView) pill.getChildAt(1);
        t.setTextColor(on ? TEXT : DIM);
        t.setTypeface(on ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT);
    }

    private void showPage(boolean edit) {
        setActive(tabEdit, edit);
        setActive(tabList, !edit);
        actionGroup.setVisibility(edit ? VISIBLE : INVISIBLE);
        if (!edit) refreshList();
        View show = edit ? editPage : listPage;
        View hide = edit ? listPage : editPage;
        hide.setVisibility(GONE);
        show.setAlpha(0f);
        show.setVisibility(VISIBLE);
        show.animate().alpha(1f).setDuration(160).start();
    }

    private void feedback(View v) {
        v.setOnTouchListener((view, e) -> {
            int a = e.getActionMasked();
            if (a == MotionEvent.ACTION_DOWN) {
                view.animate().scaleX(0.96f).scaleY(0.96f).alpha(0.85f).setDuration(80).start();
            } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_CANCEL) {
                view.animate().scaleX(1f).scaleY(1f).alpha(1f).setDuration(120).start();
            }
            return false;
        });
    }

    private TextView text(Context ctx, String s, int sp, int color, boolean bold) {
        TextView t = new TextView(ctx);
        t.setText(s);
        t.setTextColor(color);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private void applyHighlight(Editable e) {
        CodeSpan[] old = e.getSpans(0, e.length(), CodeSpan.class);
        for (CodeSpan s : old) e.removeSpan(s);
        List<LuaHighlighter.Span> spans = LuaHighlighter.highlight(e);
        for (LuaHighlighter.Span s : spans) {
            if (s.type == LuaHighlighter.DEFAULT) continue;
            e.setSpan(new CodeSpan(PALETTE[s.type]), s.start, s.end, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
        }
    }

    private void updateGutter(Editable e) {
        int lines = 1;
        for (int i = 0; i < e.length(); i++) if (e.charAt(i) == '\n') lines++;
        StringBuilder sb = new StringBuilder();
        for (int i = 1; i <= lines; i++) {
            if (i > 1) sb.append('\n');
            sb.append(i);
        }
        gutter.setText(sb);
    }

    private GradientDrawable round(int fill, int radiusDp, int stroke) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setCornerRadius(dp(radiusDp));
        if (stroke != 0) d.setStroke(Math.max(1, dp(1)), stroke);
        return d;
    }

    private GradientDrawable circle(int fill, int stroke) {
        GradientDrawable d = new GradientDrawable();
        d.setShape(GradientDrawable.OVAL);
        d.setColor(fill);
        if (stroke != 0) d.setStroke(Math.max(1, dp(1)), stroke);
        return d;
    }

    private int dp(int v) {
        return Math.round(v * density);
    }
}
