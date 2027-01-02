// BornActivity.java -- Android host shell for Born apps.
//
// This is the ONLY Java in a Born Android app, and it is pure host
// glue (the same role JS glue plays for a WASM build): it owns the
// Activity, the fullscreen SurfaceView, touch/key forwarding and
// the soft keyboard, and hands everything to libborn.so over JNI.
// All Born code, the Born runtime and the Born GUI stay in Born
// (native side); nothing app-specific lives here.
//
// Why not android.app.NativeActivity (the old pure-native path)?
// It crashed on the OPPO A18 before any Born code ran, even for a
// diagnostic build that did nothing. A plain Java Activity +
// SurfaceView is the boring, well-tested path every engine uses.
//
// JNI contract (fixed; implemented by the native side in
// libborn.so, JNI names Java_com_born_BornActivity_*):
//   nativeStart(surface, internalDir, externalDir)
//       surfaceCreated. May be called again after a
//       surfaceDestroyed/nativeSurface(null) cycle (background ->
//       foreground); the native side must handle restart.
//   nativeSurface(surfaceOrNull)
//       surfaceChanged (new size/surface) and surfaceDestroyed
//       (null). Called right after nativeStart too.
//   nativeTouch(action, x, y)
//       action 0=down, 1=up, 2=move; x/y raw surface pixels,
//       primary pointer only. Cancel is reported as up.
//   nativeKey(action, keycode, unicode)
//       action 0=down, 1=up; keycode is the Android KeyEvent
//       keycode (0 for soft-keyboard text with no key), unicode
//       is the code point (0 if none). BACK (4) is forwarded and
//       consumed here; the native side decides what it means.
//   nativeClose()
//       onDestroy.
//
// Library-pack requests (3.2.0): notify.show and audio.beep /
// audio.playWav in the Born runtime write a small request file
// into the app internal storage (born-notify.txt /
// born-audio.txt); this shell polls for them while the activity
// is alive, shows/plays them, and deletes the file. Delivery is
// asynchronous: the Born call returns true once the request is
// queued, not once it is seen or heard.
//
// Compiled to classes.dex by android-shell/regen.sh and embedded
// as base64 in src-born/apk.born (the Born APK builder). Edit
// this file, then re-run regen.sh; do not edit the embedded copy.

package com.born;

import android.Manifest;
import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.media.MediaPlayer;
import android.os.Handler;
import android.os.Looper;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.os.Build;
import android.os.Bundle;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.Window;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;

import java.io.File;
import java.io.FileInputStream;

public class BornActivity extends Activity implements SurfaceHolder.Callback {

    static {
        System.loadLibrary("born");
    }

    native void nativeStart(Surface surface, String internalDir, String externalDir);
    native void nativeSurface(Surface surface);
    native void nativeTouch(int action, int x, int y);
    native void nativeKey(int action, int keycode, int unicode);
    native void nativeClose();

    // Dark theme colors (no light flash, ever).
    private static final int COLOR_BG = 0xFF0B0E14;
    private static final int COLOR_KB_BG = 0xB31A2130;
    private static final int COLOR_KB_TEXT = 0xFFD7DEE8;

    // The hidden EditText is seeded with one space so that a
    // soft-keyboard backspace deletes the seed (visible to the
    // TextWatcher) instead of deleting nothing.
    private static final String SEED = " ";

    private SurfaceView surfaceView;
    private boolean nativeStarted;
    private int lastSurfaceW;
    private int lastSurfaceH;
    private EditText hiddenInput;
    private Button kbButton;
    private boolean keyboardShown;
    private boolean resettingInput;
    private Handler requestHandler;
    private int notifyId = 1;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        requestWindowFeature(Window.FEATURE_NO_TITLE);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
        }
        applyFullscreen();

        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(COLOR_BG);

        surfaceView = new SurfaceView(this);
        surfaceView.setBackgroundColor(COLOR_BG);
        // Born draws RGBA_8888 into the ANativeWindow buffer.
        surfaceView.getHolder().setFormat(PixelFormat.RGBA_8888);
        surfaceView.getHolder().addCallback(this);
        surfaceView.setOnTouchListener(new View.OnTouchListener() {
            @Override
            public boolean onTouch(View view, MotionEvent event) {
                forwardTouch(event);
                return true;
            }
        });
        root.addView(surfaceView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        hiddenInput = new EditText(this);
        hiddenInput.setText(SEED);
        hiddenInput.setSelection(SEED.length());
        hiddenInput.setTextColor(Color.TRANSPARENT);
        hiddenInput.setBackgroundColor(Color.TRANSPARENT);
        hiddenInput.setCursorVisible(false);
        hiddenInput.setSingleLine(true);
        // No suggestions/autocorrect: every commit is literal text
        // and composing-region rewrites stay minimal.
        hiddenInput.setInputType(InputType.TYPE_CLASS_TEXT
                | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        hiddenInput.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_FULLSCREEN);
        hiddenInput.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {
            }

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                if (resettingInput) {
                    return;
                }
                // Deletions: chars removed before the insertion
                // point. Replacing only the seed (start 0, before
                // 1, count > 0) is an IME commit, not a backspace.
                int deletions = before;
                if (start == 0 && before == SEED.length() && count > 0) {
                    deletions = 0;
                }
                for (int i = 0; i < deletions; i++) {
                    sendKey(67, 0); // KEYCODE_DEL
                }
                CharSequence inserted = s.subSequence(start, start + count);
                int i = 0;
                while (i < inserted.length()) {
                    int cp = Character.codePointAt(inserted, i);
                    int keycode = 0;
                    if (cp == '\n') {
                        keycode = 66; // KEYCODE_ENTER
                    } else if (cp == '\t') {
                        keycode = 61; // KEYCODE_TAB
                    }
                    sendKey(keycode, cp);
                    i += Character.charCount(cp);
                }
            }

            @Override
            public void afterTextChanged(Editable s) {
                if (resettingInput) {
                    return;
                }
                // Re-seed so the next backspace is observable.
                // Guarded so the reset itself forwards nothing.
                if (s.length() != SEED.length() || s.charAt(0) != ' ') {
                    resettingInput = true;
                    s.replace(0, s.length(), SEED);
                    hiddenInput.setSelection(SEED.length());
                    resettingInput = false;
                }
            }
        });
        FrameLayout.LayoutParams inputParams = new FrameLayout.LayoutParams(1, 1);
        inputParams.gravity = Gravity.TOP | Gravity.LEFT;
        root.addView(hiddenInput, inputParams);

        kbButton = new Button(this);
        kbButton.setText("KB");
        kbButton.setTextColor(COLOR_KB_TEXT);
        kbButton.setTextSize(12);
        kbButton.setBackgroundColor(COLOR_KB_BG);
        kbButton.setPadding(24, 8, 24, 8);
        kbButton.setMinWidth(0);
        kbButton.setMinHeight(0);
        kbButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View view) {
                toggleKeyboard();
            }
        });
        FrameLayout.LayoutParams kbParams = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT);
        kbParams.gravity = Gravity.TOP | Gravity.RIGHT;
        kbParams.topMargin = 16;
        kbParams.rightMargin = 16;
        root.addView(kbButton, kbParams);

        setContentView(root);
        setupNotifications();
        startRequestPolling();
    }

    // ------------------------------------------------ notify/audio requests

    private void setupNotifications() {
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationManager nm = (NotificationManager)
                    getSystemService(Context.NOTIFICATION_SERVICE);
            if (nm != null) {
                nm.createNotificationChannel(new NotificationChannel(
                        "born", "Born", NotificationManager.IMPORTANCE_DEFAULT));
            }
        }
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                        != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(
                    new String[]{Manifest.permission.POST_NOTIFICATIONS}, 1);
        }
    }

    private void startRequestPolling() {
        requestHandler = new Handler(Looper.getMainLooper());
        requestHandler.postDelayed(new Runnable() {
            @Override
            public void run() {
                pollRequests();
                if (requestHandler != null) {
                    requestHandler.postDelayed(this, 250);
                }
            }
        }, 250);
    }

    private String takeRequest(String name) {
        File file = new File(getFilesDir(), name);
        if (!file.isFile()) {
            return null;
        }
        String text = null;
        try {
            FileInputStream in = new FileInputStream(file);
            byte[] buf = new byte[(int) Math.min(file.length(), 65536)];
            int n = in.read(buf);
            in.close();
            if (n > 0) {
                text = new String(buf, 0, n, "UTF-8");
            }
        } catch (Exception ignored) {
        }
        // Delete before acting so a failure cannot loop forever.
        file.delete();
        return text;
    }

    private void pollRequests() {
        String notify = takeRequest("born-notify.txt");
        if (notify != null) {
            int split = notify.indexOf('\n');
            String title = split >= 0 ? notify.substring(0, split) : notify;
            String body = split >= 0 ? notify.substring(split + 1) : "";
            showNotification(title, body);
        }
        String audio = takeRequest("born-audio.txt");
        if (audio != null) {
            audio = audio.trim();
            if (audio.startsWith("beep ")) {
                String[] parts = audio.split(" ");
                if (parts.length == 3) {
                    try {
                        playBeep(Integer.parseInt(parts[1]),
                                Integer.parseInt(parts[2]));
                    } catch (NumberFormatException ignored) {
                    }
                }
            } else if (audio.startsWith("wav ")) {
                playWav(audio.substring(4));
            }
        }
    }

    private void showNotification(String title, String body) {
        NotificationManager nm = (NotificationManager)
                getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm == null) {
            return;
        }
        Notification.Builder builder = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(this, "born")
                : new Notification.Builder(this);
        builder.setSmallIcon(android.R.drawable.ic_dialog_info)
                .setContentTitle(title.length() > 0 ? title : body)
                .setContentText(title.length() > 0 ? body : "")
                .setStyle(new Notification.BigTextStyle().bigText(body))
                .setAutoCancel(true);
        nm.notify(notifyId++, builder.build());
    }

    private void playBeep(final int freq, final int ms) {
        new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    int rate = 8000;
                    int samples = Math.max(1, rate * ms / 1000);
                    short[] pcm = new short[samples];
                    for (int i = 0; i < samples; i++) {
                        pcm[i] = (short) (Math.sin(
                                2.0 * Math.PI * freq * i / rate) * 12000);
                    }
                    AudioTrack track = new AudioTrack(
                            AudioManager.STREAM_MUSIC, rate,
                            AudioFormat.CHANNEL_OUT_MONO,
                            AudioFormat.ENCODING_PCM_16BIT,
                            samples * 2, AudioTrack.MODE_STATIC);
                    track.write(pcm, 0, samples);
                    track.play();
                    Thread.sleep(ms + 50);
                    track.stop();
                    track.release();
                } catch (Exception ignored) {
                }
            }
        }).start();
    }

    private void playWav(String path) {
        try {
            File file = new File(path);
            if (!file.isAbsolute()) {
                file = new File(getFilesDir(), path);
            }
            final MediaPlayer player = new MediaPlayer();
            player.setDataSource(file.getAbsolutePath());
            player.setOnCompletionListener(
                    new MediaPlayer.OnCompletionListener() {
                        @Override
                        public void onCompletion(MediaPlayer mp) {
                            mp.release();
                        }
                    });
            player.prepare();
            player.start();
        } catch (Exception ignored) {
        }
    }

    private void sendKey(int keycode, int unicode) {
        nativeKey(0, keycode, unicode);
        nativeKey(1, keycode, unicode);
    }

    private void toggleKeyboard() {
        InputMethodManager imm = (InputMethodManager)
                getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm == null) {
            return;
        }
        if (keyboardShown) {
            imm.hideSoftInputFromWindow(hiddenInput.getWindowToken(), 0);
            keyboardShown = false;
        } else {
            hiddenInput.requestFocus();
            imm.showSoftInput(hiddenInput, InputMethodManager.SHOW_IMPLICIT);
            keyboardShown = true;
        }
    }

    private void applyFullscreen() {
        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyFullscreen();
        }
    }

    // ------------------------------------------------ SurfaceHolder

    @Override
    public void surfaceCreated(SurfaceHolder holder) {
        // Do not start native yet: at surfaceCreated the surface
        // often still has size 0, and the surfaceChanged that
        // immediately follows would hand native a second
        // ANativeWindow for the same surface and release the
        // first while the Born thread may already be drawing
        // into it (blank screen). Start once, from the first
        // surfaceChanged with a real size.
    }

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (width <= 0 || height <= 0) {
            return;
        }
        if (!nativeStarted) {
            nativeStarted = true;
            lastSurfaceW = width;
            lastSurfaceH = height;
            String internal = getFilesDir().getAbsolutePath();
            String external = "";
            File externalDir = getExternalFilesDir(null);
            if (externalDir != null) {
                external = externalDir.getAbsolutePath();
            }
            nativeStart(holder.getSurface(), internal, external);
        } else if (width != lastSurfaceW || height != lastSurfaceH) {
            lastSurfaceW = width;
            lastSurfaceH = height;
            nativeSurface(holder.getSurface());
        }
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        lastSurfaceW = 0;
        lastSurfaceH = 0;
        if (nativeStarted) {
            nativeSurface(null);
        }
    }

    // ------------------------------------------------ input

    private void forwardTouch(MotionEvent event) {
        int action;
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN:
                if (event.getActionIndex() != 0) {
                    return; // primary pointer only
                }
                action = 0;
                break;
            case MotionEvent.ACTION_MOVE:
                action = 2;
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                if (event.getActionIndex() != 0) {
                    return;
                }
                action = 1;
                break;
            case MotionEvent.ACTION_CANCEL:
                action = 1;
                break;
            default:
                return;
        }
        // Raw surface pixels (unscaled), primary pointer.
        nativeTouch(action, (int) event.getX(0), (int) event.getY(0));
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        // Touches outside the SurfaceView (it fills the screen, so
        // this is only a fallback; the KB button consumes its own).
        forwardTouch(event);
        return true;
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int keycode = event.getKeyCode();
        // Volume stays with the system; everything else (BACK
        // included) goes to Born and is consumed. Consuming here
        // also stops hardware/IME key events from ALSO editing
        // the hidden EditText, which would double-report through
        // the TextWatcher. Soft-keyboard text commits do not pass
        // through dispatchKeyEvent, so they still reach the
        // watcher exactly once.
        if (keycode == KeyEvent.KEYCODE_VOLUME_UP
                || keycode == KeyEvent.KEYCODE_VOLUME_DOWN
                || keycode == KeyEvent.KEYCODE_VOLUME_MUTE) {
            return super.dispatchKeyEvent(event);
        }
        if (event.getAction() == KeyEvent.ACTION_MULTIPLE) {
            String chars = event.getCharacters();
            if (chars != null) {
                int i = 0;
                while (i < chars.length()) {
                    int cp = Character.codePointAt(chars, i);
                    sendKey(keycode, cp);
                    i += Character.charCount(cp);
                }
            }
            return true;
        }
        int action = event.getAction() == KeyEvent.ACTION_UP ? 1 : 0;
        nativeKey(action, keycode, event.getUnicodeChar());
        return true;
    }

    @Override
    protected void onDestroy() {
        if (requestHandler != null) {
            requestHandler.removeCallbacksAndMessages(null);
            requestHandler = null;
        }
        nativeClose();
        super.onDestroy();
    }
}
