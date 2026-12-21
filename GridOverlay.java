package com.codemacro;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;

public final class GridOverlay extends View {
    private static final long MARK_MS = 1600;

    private final float density;
    private final Paint minor = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint major = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint label = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint labelBg = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint cross = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pillBg = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint pillText = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint ring = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipBg = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint chipX = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF rect = new RectF();

    private int rgb = 0x3ED6A0;
    private int spacing = 100;
    private int alphaPct = 55;
    private float[] minorLines = new float[0];
    private float[] majorLines = new float[0];
    private int minorCount;
    private int majorCount;

    private boolean has;
    private float tx;
    private float ty;
    private boolean markOn;
    private float mx;
    private float my;
    private long markAt;
    private int taps;
    private boolean closeDown;

    public GridOverlay(Context ctx) {
        super(ctx);
        density = ctx.getResources().getDisplayMetrics().density;
        setClickable(true);
        setFocusable(false);
        try {
            setPointerIcon(PointerIcon.getSystemIcon(ctx, PointerIcon.TYPE_CROSSHAIR));
        } catch (Throwable ignored) {
        }
        label.setTextSize(sp(10));
        label.setTypeface(Typeface.MONOSPACE);
        pillText.setTextSize(sp(17));
        pillText.setTypeface(Typeface.create(Typeface.MONOSPACE, Typeface.BOLD));
        pillText.setColor(Color.WHITE);
        pillBg.setColor(0xE6101418);
        labelBg.setColor(0x99000000);
        cross.setStrokeWidth(Math.max(1f, dp(1.5f)));
        ring.setStyle(Paint.Style.STROKE);
        ring.setStrokeWidth(dp(2.5f));
        chipBg.setColor(0xE6101418);
        chipX.setColor(Color.WHITE);
        chipX.setStrokeWidth(dp(2.5f));
        chipX.setStrokeCap(Paint.Cap.ROUND);
        applyStyle();
    }

    private float dp(float v) {
        return v * density;
    }

    private float sp(float v) {
        return v * density;
    }

    public void setStyle(int argb, int spacingPx, int alphaPercent) {
        rgb = argb & 0xFFFFFF;
        spacing = Math.max(10, Math.min(1000, spacingPx));
        alphaPct = Math.max(2, Math.min(100, alphaPercent));
        applyStyle();
        rebuildLines();
        invalidate();
    }

    private void applyStyle() {
        final int a = Math.round(255f * alphaPct / 100f);
        final int r = (rgb >> 16) & 0xFF;
        final int g = (rgb >> 8) & 0xFF;
        final int b = rgb & 0xFF;
        minor.setColor(Color.argb(Math.max(20, a * 6 / 10), r, g, b));
        minor.setStrokeWidth(1f);
        major.setColor(Color.argb(a, r, g, b));
        major.setStrokeWidth(Math.max(2f, dp(1.2f)));
        label.setColor(Color.argb(Math.max(160, a), r, g, b));
        cross.setColor(Color.argb(255, r, g, b));
        ring.setColor(Color.argb(255, r, g, b));
    }

    private void rebuildLines() {
        final int w = getWidth();
        final int h = getHeight();
        if (w <= 0 || h <= 0) {
            minorCount = 0;
            majorCount = 0;
            return;
        }
        final int nx = w / spacing + 1;
        final int ny = h / spacing + 1;
        final int total = nx + ny;
        if (minorLines.length < total * 4) minorLines = new float[total * 4];
        if (majorLines.length < total * 4) majorLines = new float[total * 4];
        minorCount = 0;
        majorCount = 0;
        for (int i = 0; i < nx; i++) {
            final float x = i * spacing;
            addLine(i % 5 == 0, x, 0, x, h);
        }
        for (int j = 0; j < ny; j++) {
            final float y = j * spacing;
            addLine(j % 5 == 0, 0, y, w, y);
        }
    }

    private void addLine(boolean isMajor, float x1, float y1, float x2, float y2) {
        final float[] arr = isMajor ? majorLines : minorLines;
        final int n = (isMajor ? majorCount : minorCount) * 4;
        arr[n] = x1;
        arr[n + 1] = y1;
        arr[n + 2] = x2;
        arr[n + 3] = y2;
        if (isMajor) majorCount++;
        else minorCount++;
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        rebuildLines();
        CodeMacroHost.reportSize(w, h);
    }

    public void mark(float x, float y) {
        mx = x;
        my = y;
        markAt = SystemClock.uptimeMillis();
        markOn = true;
        postInvalidateOnAnimation();
    }

    private float chipCx() {
        return getWidth() - dp(30);
    }

    private float chipCy() {
        return dp(30);
    }

    private boolean inChip(float x, float y) {
        final float dx = x - chipCx();
        final float dy = y - chipCy();
        final float r = dp(26);
        return dx * dx + dy * dy <= r * r;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        final float x = e.getX();
        final float y = e.getY();
        final int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            closeDown = inChip(x, y);
            if (taps < 3) {
                taps++;
                final int[] loc = new int[2];
                getLocationOnScreen(loc);
                CodeMacroHost.log("grid tap local=" + Math.round(x) + "," + Math.round(y) + " raw=" + Math.round(e.getRawX()) + ","
                        + Math.round(e.getRawY()) + " viewOnScreen=" + loc[0] + "," + loc[1] + " size=" + getWidth() + "x" + getHeight()
                        + " source=0x" + Integer.toHexString(e.getSource()) + " tool=" + e.getToolType(0));
            }
        }
        if (closeDown) {
            if (action == MotionEvent.ACTION_UP) {
                closeDown = false;
                if (inChip(x, y)) CodeMacroHost.gridClosedByUser();
            } else if (action == MotionEvent.ACTION_CANCEL) {
                closeDown = false;
            }
            return true;
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_UP) {
            tx = x;
            ty = y;
            has = true;
            invalidate();
        }
        return true;
    }

    @Override
    public boolean onHoverEvent(MotionEvent e) {
        final int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_HOVER_MOVE || action == MotionEvent.ACTION_HOVER_ENTER) {
            if (!closeDown) {
                tx = e.getX();
                ty = e.getY();
                has = true;
                invalidate();
            }
        }
        return true;
    }

    @Override
    protected void onDraw(Canvas c) {
        final int w = getWidth();
        final int h = getHeight();
        if (minorCount > 0) c.drawLines(minorLines, 0, minorCount * 4, minor);
        if (majorCount > 0) c.drawLines(majorLines, 0, majorCount * 4, major);
        drawLabels(c, w, h);
        if (has) drawCrosshair(c, w, h);
        if (markOn) drawMark(c);
        drawPill(c, w);
        drawChip(c);
    }

    private void drawLabels(Canvas c, int w, int h) {
        final float pad = dp(2);
        final float asc = -label.ascent();
        final float hgt = asc + label.descent();
        for (int i = 0; i * spacing < w; i += 5) {
            final String s = String.valueOf(i * spacing);
            final float x = i * spacing + pad;
            final float tw = label.measureText(s);
            rect.set(x - pad, 0, x + tw + pad, hgt + pad);
            c.drawRect(rect, labelBg);
            c.drawText(s, x, asc + pad / 2, label);
        }
        for (int j = 1; j * spacing < h; j += 5) {
            final String s = String.valueOf(j * spacing);
            final float y = j * spacing + pad;
            final float tw = label.measureText(s);
            rect.set(0, y, tw + pad * 2, y + hgt + pad);
            c.drawRect(rect, labelBg);
            c.drawText(s, pad, y + asc + pad / 2, label);
        }
    }

    private void drawCrosshair(Canvas c, int w, int h) {
        c.drawLine(tx, 0, tx, h, cross);
        c.drawLine(0, ty, w, ty, cross);
        ring.setAlpha(255);
        c.drawCircle(tx, ty, dp(14), ring);
    }

    private void drawMark(Canvas c) {
        final long age = SystemClock.uptimeMillis() - markAt;
        if (age >= MARK_MS) {
            markOn = false;
            return;
        }
        final float t = age / (float) MARK_MS;
        final float rad = dp(10) + dp(34) * t;
        ring.setAlpha(Math.round(255 * (1f - t)));
        c.drawCircle(mx, my, rad, ring);
        c.drawCircle(mx, my, dp(4), ring);
        ring.setAlpha(255);
        postInvalidateOnAnimation();
    }

    private void drawPill(Canvas c, int w) {
        final String s = has ? "X " + Math.round(tx) + "   Y " + Math.round(ty) : "Tap anywhere to read a pixel";
        final float tw = pillText.measureText(s);
        final float padX = dp(16);
        final float padY = dp(8);
        final float asc = -pillText.ascent();
        final float hgt = asc + pillText.descent();
        final float left = (w - tw) / 2f - padX;
        final float top = dp(10);
        rect.set(left, top, left + tw + padX * 2, top + hgt + padY * 2);
        c.drawRoundRect(rect, rect.height() / 2f, rect.height() / 2f, pillBg);
        c.drawText(s, left + padX, top + padY + asc, pillText);
    }

    private void drawChip(Canvas c) {
        final float cx = chipCx();
        final float cy = chipCy();
        c.drawCircle(cx, cy, dp(20), chipBg);
        final float k = dp(7);
        c.drawLine(cx - k, cy - k, cx + k, cy + k, chipX);
        c.drawLine(cx - k, cy + k, cx + k, cy - k, chipX);
    }
}
