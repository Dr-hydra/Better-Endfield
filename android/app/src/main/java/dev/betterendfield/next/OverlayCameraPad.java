package dev.betterendfield.next;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.view.MotionEvent;
import android.view.View;

/** Movement uses the camera module's existing four direction keys. Look uses relative pixels. */
final class OverlayCameraPad extends View {
    interface Input {
        void key(int key, int action);
        void look(int x, int y);
    }

    private final Input input;
    private final OverlayUi.Palette style;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final boolean movement;
    private final float density;
    private int pointer = -1, horizontal, vertical;
    private float px, py, dx, dy;

    OverlayCameraPad(Context context, OverlayUi.Palette style, boolean movement, Input input) {
        super(context);
        this.style = style;
        this.movement = movement;
        this.input = input;
        density = getResources().getDisplayMetrics().density;
        setContentDescription(Text.of(movement ? "移动摇杆" : "划动转向"));
        setClickable(true);
    }

    private float radius() { return Math.min(getWidth(), getHeight()) * .39f; }

    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float r = radius();
        canvas.translate(getWidth() / 2f, getHeight() / 2f);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setStrokeWidth(1.4f * density);
        paint.setColor(style.track());
        if (movement) {
            canvas.drawCircle(0, 0, r, paint);
            for (int i = 0; i < 4; ++i) {
                canvas.drawLine(-.10f*r, -.71f*r, 0, -.81f*r, paint);
                canvas.drawLine(.10f*r, -.71f*r, 0, -.81f*r, paint);
                canvas.rotate(90);
            }
            canvas.translate(dx * r * .65f, dy * r * .65f);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(pointer >= 0 ? style.signal() : style.tile());
            canvas.drawCircle(0, 0, r * .35f, paint);
            paint.setStyle(Paint.Style.STROKE); paint.setColor(style.accent());
            canvas.drawCircle(0, 0, r * .35f, paint);
        } else {
            if (pointer >= 0) canvas.translate(dx, dy);
            else canvas.translate(0, -9 * density);
            paint.setColor(style.accent());
            canvas.drawCircle(0, 0, .23f * r, paint);
            for (int i = 0; i < 4; ++i) {
                canvas.drawLine(0, -.39f * r, 0, -.14f * r, paint);
                canvas.rotate(90);
            }
            if (pointer < 0) {
                paint.setColor(style.muted()); paint.setStyle(Paint.Style.FILL);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setTextSize(12 * density);
                canvas.drawText(Text.of("划动转向"), 0, .4f * r + 15 * density, paint);
            }
        }
    }

    private void direction(int x, int y) {
        int oldX = horizontal, oldY = vertical;
        horizontal = x; vertical = y;
        if (x != oldX) {
            if (oldX != 0) input.key(oldX, NativeCommandBridge.KEY_RELEASE);
            if (x != 0) input.key(x, NativeCommandBridge.KEY_PRESS);
        }
        if (y != oldY) {
            if (oldY != 0) input.key(oldY, NativeCommandBridge.KEY_RELEASE);
            if (y != 0) input.key(y, NativeCommandBridge.KEY_PRESS);
        }
    }

    private void track(float x, float y) {
        dx = x - getWidth() / 2f; dy = y - getHeight() / 2f;
        if (movement) {
            float distance = (float) Math.hypot(dx, dy);
            float scale = Math.max(1f, Math.max(radius(), distance));
            dx /= scale; dy /= scale;
            // The centre is neutral. A diagonal engages two keys without faster toggling near an axis.
            float threshold = Math.max(radius() * .19f, distance * .38f);
            int h = Math.abs(x - getWidth() / 2f) <= threshold ? 0 : dx < 0 ? Hotkeys.MOVE_LEFT : Hotkeys.MOVE_RIGHT;
            int v = Math.abs(y - getHeight() / 2f) <= threshold ? 0 : dy < 0 ? Hotkeys.MOVE_FORWARD : Hotkeys.MOVE_BACK;
            direction(h, v);
        } else {
            int moveX = Math.round(x - px), moveY = Math.round(y - py);
            px += moveX; py += moveY;
            if (moveX != 0 || moveY != 0) input.look(moveX, moveY);
        }
        invalidate();
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!isEnabled()) return false;
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                pointer = event.getPointerId(0);
                px = event.getX(); py = event.getY();
                getParent().requestDisallowInterceptTouchEvent(true);
                track(px, py);
                break;
            case MotionEvent.ACTION_MOVE:
                int index = event.findPointerIndex(pointer);
                if (index >= 0) track(event.getX(index), event.getY(index));
                break;
            case MotionEvent.ACTION_POINTER_UP:
                if (event.getPointerId(event.getActionIndex()) != pointer) break;
                finish();
                break;
            case MotionEvent.ACTION_UP:
                if (pointer >= 0) performClick();
                finish();
                break;
            case MotionEvent.ACTION_CANCEL:
                finish();
                break;
        }
        return true;
    }

    @Override public boolean performClick() { super.performClick(); return true; }

    private void finish() {
        direction(0, 0);
        reset();
        if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(false);
    }

    // GameOverlay releases all native keys in one operation on focus loss, collapse or tab change.
    void reset() {
        pointer = -1;
        horizontal = vertical = 0;
        dx = dy = 0;
        invalidate();
    }
}
