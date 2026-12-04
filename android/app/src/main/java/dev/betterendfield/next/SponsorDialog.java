package dev.betterendfield.next;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.net.Uri;
import android.os.Environment;
import android.provider.MediaStore;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.ScrollView;
import android.widget.Toast;

import androidx.activity.ComponentDialog;
import androidx.compose.ui.platform.ComposeView;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Arrays;

import dev.betterendfield.next.ui.BemActionItem;
import dev.betterendfield.next.ui.BemActions;
import dev.betterendfield.next.ui.BemPanel;
import dev.betterendfield.next.ui.BemRow;
import dev.betterendfield.next.ui.BemSettingsState;
import dev.betterendfield.next.ui.BemText;

/** Local channel chooser; payment is handled by each provider. */
final class SponsorDialog {
    private static final String AFDIAN = "https://afdian.com/u/e9a7e6ac6fa411ed980752540025c377";
    private static final String PAYPAL = "https://paypal.me/hydra405";
    private static final String KOFI = "https://ko-fi.com/hydra405";

    private SponsorDialog() {}

    static void show(Activity activity) {
        ComponentDialog dialog = new ComponentDialog(activity);
        BemSettingsState state = new BemSettingsState();
        state.submit(Arrays.asList(
                new BemText("note", Text.of("赞助完全自愿，不影响任何功能。支付由各平台自行处理。")),
                new BemActions("channels", Arrays.asList(
                        new BemActionItem(activity.getString(R.string.sponsor_wechat), true,
                                () -> showWechat(activity)),
                        new BemActionItem(activity.getString(R.string.sponsor_afdian), false,
                                () -> open(activity, AFDIAN)))),
                new BemActions("channels_global", Arrays.asList(
                        new BemActionItem(activity.getString(R.string.sponsor_paypal), false,
                                () -> open(activity, PAYPAL)),
                        new BemActionItem(activity.getString(R.string.sponsor_kofi), false,
                                () -> open(activity, KOFI))))));

        ComposeView view = new ComposeView(activity);
        BemPanel.bind(view, activity.getString(R.string.sponsor), Text.of("关闭"),
                dialog::dismiss, state);
        dialog.setContentView(view, new ViewGroup.LayoutParams(-1, -2));
        dialog.show();
        Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
            int width = activity.getResources().getDisplayMetrics().widthPixels;
            window.setLayout(Math.min(width - dp(activity, 32), dp(activity, 420)),
                    ViewGroup.LayoutParams.WRAP_CONTENT);
        }
    }

    private static void showWechat(Activity activity) {
        ImageView image = new ImageView(activity);
        try (InputStream input = activity.getResources().openRawResource(R.raw.sponsor_wechat)) {
            Bitmap bitmap = BitmapFactory.decodeStream(input);
            if (bitmap == null) throw new IOException("Image decoding failed");
            image.setImageBitmap(bitmap);
        } catch (IOException | RuntimeException failure) {
            Toast.makeText(activity, R.string.sponsor_load_failed, Toast.LENGTH_SHORT).show();
            return;
        }
        image.setContentDescription(activity.getString(R.string.sponsor_wechat));
        image.setAdjustViewBounds(true);
        image.setScaleType(ImageView.ScaleType.FIT_CENTER);
        image.setPadding(dp(activity, 16), dp(activity, 8), dp(activity, 16), dp(activity, 8));
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(image, new ViewGroup.LayoutParams(-1, -2));
        AlertDialog dialog = new AlertDialog.Builder(activity).setTitle(R.string.sponsor_wechat)
                .setView(scroll).setPositiveButton(R.string.sponsor_save, null)
                .setNegativeButton(R.string.sponsor_close, null).create();
        dialog.setOnShowListener(ignored -> dialog.getButton(AlertDialog.BUTTON_POSITIVE)
                .setOnClickListener(view -> saveWechat(activity, dialog)));
        dialog.show();
    }

    private static void saveWechat(Activity activity, AlertDialog dialog) {
        Button save = dialog.getButton(AlertDialog.BUTTON_POSITIVE);
        save.setEnabled(false);
        save.setText(R.string.sponsor_saving);
        Context context = activity.getApplicationContext();
        new Thread(() -> {
            boolean saved = writeImage(context);
            activity.runOnUiThread(() -> {
                if (activity.isDestroyed() || activity.isFinishing()) return;
                Toast.makeText(context, saved ? R.string.sponsor_saved : R.string.sponsor_save_failed,
                        Toast.LENGTH_LONG).show();
                if (dialog.isShowing()) {
                    save.setEnabled(true);
                    save.setText(R.string.sponsor_save);
                }
            });
        }, "SponsorImageSave").start();
    }

    private static boolean writeImage(Context context) {
        ContentResolver resolver = context.getContentResolver();
        Uri image = null;
        try {
            ContentValues values = new ContentValues();
            values.put(MediaStore.Images.Media.DISPLAY_NAME, "Hydra-WeChat-Support.png");
            values.put(MediaStore.Images.Media.MIME_TYPE, "image/png");
            values.put(MediaStore.Images.Media.RELATIVE_PATH,
                    Environment.DIRECTORY_PICTURES + "/BetterEndfieldNext");
            values.put(MediaStore.Images.Media.IS_PENDING, 1);
            image = resolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
            if (image == null) throw new IOException("Image destination unavailable");
            try (InputStream input = context.getResources().openRawResource(R.raw.sponsor_wechat);
                 OutputStream output = resolver.openOutputStream(image)) {
                if (output == null) throw new IOException("Image output unavailable");
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) output.write(buffer, 0, count);
            }
            values.clear();
            values.put(MediaStore.Images.Media.IS_PENDING, 0);
            if (resolver.update(image, values, null, null) != 1)
                throw new IOException("Image publication failed");
            return true;
        } catch (IOException | RuntimeException failure) {
            if (image != null) {
                try { resolver.delete(image, null, null); }
                catch (RuntimeException ignored) {}
            }
            return false;
        }
    }

    private static void open(Activity activity, String url) {
        try { activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url))); }
        catch (RuntimeException unavailable) {
            Toast.makeText(activity, R.string.sponsor_open_failed, Toast.LENGTH_SHORT).show();
        }
    }

    private static int dp(Context context, int value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }
}
