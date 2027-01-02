# Born Android shell (`android-shell/`)

The one piece of Java in a Born Android app: `com.born.BornActivity`,
a plain `Activity` + fullscreen `SurfaceView` that hands the surface,
touch, keys and the soft keyboard to `libborn.so` over JNI. It is
host glue only — the same role JS glue plays for a WASM build. All
Born code, the Born runtime and the Born GUI stay in Born (native
side); nothing app-specific lives here.

## Why not NativeActivity?

The first Born Android path was pure native:
`android.app.NativeActivity` + `libborn.so`, no Java at all
(`hasCode=false`). It crashed on the OPPO A18, even for a minimal
diagnostic build. The root cause was not isolated (no emulator
or logcat was available on the build VM). A Java Activity +
SurfaceView is the boring, well-tested path every engine uses, so
that is the default now. The NativeActivity packaging is still in
`src-born/apk.born` as `apkBuildEx(..., javaShell=false)` for
comparison/debugging; it is not the default.

Status, honestly: this shell is implemented and the APKs it
ships in pass structural and signature verification
(`apksigner` v2, `aapt2` badging, `dexdump` natives, `.so` JNI
exports; stage 2 == stage 3 byte-identical). Born Notes was
device-tested on the maintainer's OPPO A18: install, open, UI,
and the soft keyboard work with no crash. The 3.2.0
notify/audio request queue (below) is implemented and
structurally verified but not yet device-verified; do not
describe that queue as device-verified until it is checked.

## JNI contract (fixed)

Implemented by the native side in `libborn.so`
(`Java_com_born_BornActivity_*`):

| Java native method | When | Notes |
| --- | --- | --- |
| `nativeStart(Surface, String internal, String external)` | `surfaceCreated` | `internal` = `getFilesDir()`, `external` = `getExternalFilesDir(null)` or `""`. May be called again after a destroy cycle (background → foreground); native must handle restart. |
| `nativeSurface(Surface)` | `surfaceChanged` / `surfaceDestroyed` | New surface on change, `null` on destroy. Also called right after `nativeStart`. |
| `nativeTouch(int action, int x, int y)` | touch on the surface | action 0=down, 1=up, 2=move; raw surface pixels, primary pointer only; cancel = up. |
| `nativeKey(int action, int keycode, int unicode)` | hardware keys + soft keyboard | action 0=down, 1=up; Android keycode (0 = soft-keyboard text with no key), unicode code point (0 if none). BACK (4) is forwarded and consumed; native decides what it means. Volume keys stay with the system. |
| `nativeClose()` | `onDestroy` | |

Soft keyboard: a small dark **KB** button (top-right) toggles a
hidden 1×1 transparent `EditText` seeded with one space. Inserted
text is forwarded char by char as `nativeKey` down/up (newline →
keycode 66, tab → 61); deletions (including deleting the seed) are
forwarded as keycode 67 (DEL). The seed is restored after every
change, guarded against watcher loops. `dispatchKeyEvent` consumes
every key it forwards, so hardware/IME key events cannot also edit
the `EditText` and double-report through the `TextWatcher`;
soft-keyboard text commits bypass `dispatchKeyEvent` and reach the
watcher exactly once.

The activity is dark and fullscreen (immersive sticky, keep-screen-on,
`@android:style/Theme.Black.NoTitleBar.Fullscreen` in the manifest)
and handles config changes itself (`configChanges` in the manifest),
so rotation/resize arrives as `surfaceChanged`, not a recreate.

## How it ships

Born users never need Java, the Android SDK, Gradle, or Kotlin
at build time. The shell is compiled
once by a Born developer to `classes.dex` (13,624 bytes),
base64-embedded in
`src-born/apk.born` between the `GENERATED SHELL DEX` markers, and
the Born-written APK builder (`apkBuild` → `apkBuildEx(...,
javaShell=true)`) writes it into every APK as `classes.dex`
(align 4) next to `lib/arm64-v8a/libborn.so`, with
`hasCode=true` and activity `com.born.BornActivity` in the binary
manifest.

## Notifications and audio queue (since 3.2.0)

`notify.show` and `audio.beep`/`audio.playWav` in an APK write
a small request file in app internal storage (`born-notify.txt`
as `title\nbody`, `born-audio.txt` as `beep <freq> <ms>` or
`wav <path>`, atomically via a temp file plus rename). The
activity polls for these files every 250 ms, deletes each
before acting, and posts a notification (creating a channel,
requesting `POST_NOTIFICATIONS` on Android 13+) or plays the
tone (generated PCM via `AudioTrack`) / WAV (`MediaPlayer`,
relative paths resolved against `getFilesDir()`). Polling
stops in `onDestroy`. From Born, `true` means the request was
queued asynchronously, not that it was delivered or heard.
In an android-console ELF there is no shell, so these return
`false`.

## Regenerating after editing the shell

```sh
android-shell/regen.sh
```

That runs `javac -source 8 -target 8` against
`platforms/android-34/android.jar`, then `d8 --min-api 24`, checks
the dex with `dexdump`, and splices the new base64 into
`src-born/apk.born`. Toolchain lookup: `$BORN_JDK` /
`$BORN_ANDROID_SDK` / `$ANDROID_HOME`, defaulting to
`~/workspace/tools/android-build/{jdk17,sdk}`. Then rebuild the Born
compiler as usual so the new dex is embedded in it. Never edit the
generated base64 block by hand.

`build/` here is scratch output (classes + dex) and is not shipped;
the embedded copy in `apk.born` is the source of truth for builds.
