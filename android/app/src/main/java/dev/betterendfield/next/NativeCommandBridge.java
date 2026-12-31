package dev.betterendfield.next;

final class NativeCommandBridge {
    /** Matches betterendfieldnext::VirtualKeyAction in native/shared/android_compat. */
    static final int KEY_RELEASE = 0;
    static final int KEY_PRESS = 1;
    static final int KEY_PULSE = 2;

    private NativeCommandBridge() {}

    static native boolean submit(String payload);

    static native String status();

    /**
     * Presses a Windows virtual-key code in the latch the ported desktop modules
     * poll through GetAsyncKeyState. Returns false when the native library is
     * present but rejected the code.
     */
    static native boolean key(int virtualKey, int action);

    static native void releaseKeys();
    static native int protocolVersion();
    static native void updateLogging(String settings);
    static native String runtimeStatus();
    /** Queues a prepared BEM snapshot; Unity applies it on a later frame. */
    static native boolean updateCustomModelConfig(String configuration);
    /** Null id reads the active generation. State -1 changes only speed. Null result rejects a stale command. */
    static native String modelDrivers(String generation, String id, int state, int speedMillis);
    static native void frame();
    static native boolean mediaScreen(int action, double value);
    static native String mediaScreenStatus();
    static native void foreground(boolean visible);
    static native boolean pcMouseCaptureRequested();
    static native int pcMouseCursorMode();
    static native void pcMouseAbsolute(float x, float y);
    static native void pcMouseDirectTouch(boolean active);
    static native void pcMouseCaptured(boolean captured);
    static native void pcMouseMotion(float dx, float dy);
    static native void look(int dx, int dy);
    static native void cameraValues(float speed, float fov);
    static native boolean globalFov(boolean enabled, float fov);
    private static native byte[] mmdStatusUtf8();
    static String mmdStatus() {
        byte[] json = mmdStatusUtf8();
        return json == null ? "{}" : new String(json, java.nio.charset.StandardCharsets.UTF_8);
    }
    private static native boolean mmd(int type, int argument, double value, String text);
    static boolean mmdCommand(String command) {
        try {
            org.json.JSONObject value = new org.json.JSONObject(command);
            return mmd(value.getInt("type"), value.optInt("argument", -1),
                    value.optDouble("value", 0), value.optString("text", ""));
        } catch (org.json.JSONException invalid) { return false; }
    }

    // Section 13 driver sound effects: independent MediaPlayer voices, mixed by
    // the OS alongside the game's own audio.
    static int driverAudioStart(String key, String path, float gain, boolean loop) {
        return DriverAudio.start(key, path, gain, loop);
    }
    static void driverAudioStop(String key) { DriverAudio.stop(key); }
    static void driverAudioStopAll() { DriverAudio.stopAll(); }
    static String driverAudioStatus() { return DriverAudio.status(); }

    // Called through the explicitly bound module ClassLoader from native.
    static long audioOpen(String path) { return MmdAudio.open(path); }
    static int audioControl(long token, int operation, double value) { return MmdAudio.control(token, operation, value); }
    static double[] audioStatus(long token) { return MmdAudio.status(token); }
    static String audioError(long token) { return MmdAudio.error(token); }
}
