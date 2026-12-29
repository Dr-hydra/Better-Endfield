package dev.betterendfield.next;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

/** Lightweight platform-only controls. Resource IDs and launcher artwork never enter the game's view tree. */
class OverlayUi {
    record Palette(int bg, int tile, int field, int line, int ink, int muted, int accent, int signal,
                   int onSignal, int track, int radius) {
        static final Palette DARK = new Palette(0xff12161c, 0xff20262f, 0xff0d1117, 0xff343c46,
                0xfff4f6f8, 0xffa7b0bc, 0xffffc845, 0xffffc845, 0xff120e03, 0xff39424f, 9);
        static Palette from(Bundle reply) {
            int[] colors = reply.getIntArray("palette");
            if (colors == null || colors.length != 11) return DARK;
            return new Palette(colors[0], colors[1], colors[2], colors[3], colors[4], colors[5],
                    colors[6], colors[7], colors[8], colors[9], colors[10]);
        }
    }

    final Activity activity;
    Palette style;

    OverlayUi(Activity activity, Palette style) { this.activity = activity; this.style = style; }

    final int dp(int value) { return Math.round(value * activity.getResources().getDisplayMetrics().density); }
    final void toast(String message) { Toast.makeText(activity, message, Toast.LENGTH_SHORT).show(); }
    final LinearLayout column() {
        LinearLayout v = new LinearLayout(activity);
        v.setOrientation(LinearLayout.VERTICAL);
        v.setMotionEventSplittingEnabled(true);
        return v;
    }
    final LinearLayout row() {
        LinearLayout v = new LinearLayout(activity);
        v.setOrientation(LinearLayout.HORIZONTAL);
        v.setGravity(Gravity.CENTER_VERTICAL);
        v.setMotionEventSplittingEnabled(true);
        return v;
    }
    final LinearLayout.LayoutParams height(int value) { return new LinearLayout.LayoutParams(-1, dp(value)); }
    final LinearLayout.LayoutParams stacked(int margin) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2);
        p.topMargin = dp(margin);
        return p;
    }
    final LinearLayout.LayoutParams cell(int margin) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -2, 1);
        p.leftMargin = dp(margin);
        return p;
    }
    final LinearLayout.LayoutParams weighted(int index) { return cell(index > 0 ? 6 : 0); }
    final LinearLayout strip(View... views) {
        LinearLayout row = row();
        for (int i = 0; i < views.length; ++i) row.addView(views[i], weighted(i));
        return row;
    }
    final TextView text(String value, int size, int color) {
        TextView v = new TextView(activity);
        v.setText(value); v.setTextSize(size); v.setTextColor(color);
        v.setIncludeFontPadding(false);
        v.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return v;
    }
    final TextView title(String value) {
        TextView label = text(value, 13, style.muted);
        label.setPadding(dp(2), dp(5), dp(2), dp(3));
        return label;
    }
    final GradientDrawable surface(int color, int radius, int border) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color); d.setCornerRadius(dp(radius));
        if (border != Color.TRANSPARENT) d.setStroke(dp(1), border);
        return d;
    }
    final StateListDrawable buttonBackground() {
        StateListDrawable d = new StateListDrawable();
        d.addState(new int[]{android.R.attr.state_pressed}, surface(style.field, style.radius, style.accent));
        d.addState(new int[]{android.R.attr.state_selected}, surface(style.signal, style.radius, Color.TRANSPARENT));
        d.addState(new int[]{}, surface(style.tile, style.radius, style.line));
        return d;
    }
    final TextView smallButton(String title) {
        TextView v = text(title, 13, style.ink);
        v.setGravity(Gravity.CENTER); v.setMinimumHeight(dp(42)); v.setPadding(dp(4), dp(4), dp(4), dp(4));
        v.setTextColor(new ColorStateList(new int[][]{{android.R.attr.state_pressed}, {android.R.attr.state_selected}, {}},
                new int[]{style.accent, style.onSignal, style.ink}));
        v.setBackground(buttonBackground());
        return v;
    }
    final TextView action(String label, Runnable run) {
        TextView v = smallButton(label);
        v.setOnClickListener(ignored -> run.run());
        return v;
    }
    final Switch toggle(String label) {
        Switch view = new Switch(activity);
        view.setContentDescription(label);
        view.setShowText(false);
        view.setMinimumHeight(dp(44)); view.setMinWidth(dp(48));
        view.setGravity(Gravity.CENTER_VERTICAL);
        // Host themes can supply nearly transparent tints and ripples. Draw both
        // parts explicitly so disabled switches remain legible on the game surface.
        int radius = style.radius == 6 ? 12 : 2;
        GradientDrawable thumb = surface(Color.WHITE, radius, Color.TRANSPARENT);
        thumb.setSize(dp(16), dp(16));
        GradientDrawable track = surface(Color.WHITE, radius, Color.TRANSPARENT);
        track.setSize(dp(44), dp(22));
        view.setTrackDrawable(track);
        view.setThumbDrawable(new android.graphics.drawable.InsetDrawable(thumb, dp(3)));
        view.setSwitchMinWidth(dp(44));
        view.setTrackTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}},
                new int[]{style.signal, style.track}));
        view.setThumbTintList(new ColorStateList(new int[][]{{android.R.attr.state_checked}, {}},
                new int[]{style.onSignal, Color.luminance(style.bg) < .5f ? 0xffe1e7ed : Color.WHITE}));
        view.setSplitTrack(false);
        return view;
    }
    final LinearLayout switchRow(String title, int kind, Switch toggle) {
        LinearLayout line = row();
        line.setPadding(dp(10), 0, dp(7), 0);
        line.setBackground(surface(style.tile, style.radius, style.line));
        line.addView(new ControlIcon(activity, kind, style.accent), new LinearLayout.LayoutParams(dp(20), dp(20)));
        line.addView(text(title, 14, style.ink), cell(9));
        line.addView(toggle);
        return line;
    }
    final void styleSlider(SeekBar bar) {
        bar.setProgressTintList(ColorStateList.valueOf(style.accent));
        bar.setProgressBackgroundTintList(ColorStateList.valueOf(style.track));
        bar.setThumbTintList(ColorStateList.valueOf(style.accent));
        bar.setSplitTrack(false); bar.setPadding(dp(12), 0, dp(12), 0);
    }
    static void available(View view, boolean enabled) {
        view.setEnabled(enabled);
        view.setAlpha(enabled ? 1f : .55f);
    }
}
