#!/bin/sh
# regen.sh -- rebuild the Born Android Java shell dex and re-embed
# it into src-born/apk.born (between the GENERATED SHELL DEX
# markers). Run this after editing com/born/BornActivity.java.
# The shipped Born compiler needs no Java/Android SDK at build
# time for user apps: it carries this dex as base64 and writes it
# into the APK as classes.dex. This script is only for Born
# developers changing the shell itself.
#
# Toolchain lookup (first match wins):
#   JDK:  $BORN_JDK, ~/workspace/tools/android-build/jdk17, PATH
#   SDK:  $BORN_ANDROID_SDK, $ANDROID_HOME, $ANDROID_SDK_ROOT,
#         ~/workspace/tools/android-build/sdk
# Needs: javac, platforms/android-34/android.jar,
#        build-tools/34.0.0/d8 (+ dexdump for the check), python3.
set -eu

SHELL_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_DIR=$(dirname "$SHELL_DIR")
APK_BORN="$REPO_DIR/src-born/apk.born"
BUILD_DIR="$SHELL_DIR/build"

if [ -n "${BORN_JDK:-}" ]; then
  JAVAC="$BORN_JDK/bin/javac"
  export JAVA_HOME="$BORN_JDK"
elif [ -x "$HOME/workspace/tools/android-build/jdk17/bin/javac" ]; then
  JAVAC="$HOME/workspace/tools/android-build/jdk17/bin/javac"
  export JAVA_HOME="$HOME/workspace/tools/android-build/jdk17"
else
  JAVAC=$(command -v javac)
fi
# d8/dexdump are shell wrappers that exec `java` from PATH.
export PATH="$(dirname "$JAVAC"):$PATH"

SDK=""
for cand in "${BORN_ANDROID_SDK:-}" "${ANDROID_HOME:-}" \
            "${ANDROID_SDK_ROOT:-}" \
            "$HOME/workspace/tools/android-build/sdk"; do
  if [ -n "$cand" ] && [ -f "$cand/platforms/android-34/android.jar" ]; then
    SDK="$cand"
    break
  fi
done
if [ -z "$SDK" ]; then
  echo "regen.sh: no Android SDK with platforms/android-34/android.jar found" >&2
  echo "  set BORN_ANDROID_SDK or ANDROID_HOME" >&2
  exit 1
fi
ANDROID_JAR="$SDK/platforms/android-34/android.jar"
BUILD_TOOLS="$SDK/build-tools/34.0.0"

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR/classes"

echo "javac  com/born/BornActivity.java"
"$JAVAC" -source 8 -target 8 -cp "$ANDROID_JAR" \
  -d "$BUILD_DIR/classes" "$SHELL_DIR/com/born/BornActivity.java"

echo "d8     --min-api 24 -> build/classes.dex"
"$BUILD_TOOLS/d8" --min-api 24 --output "$BUILD_DIR" \
  "$BUILD_DIR"/classes/com/born/*.class

echo "dexdump check:"
"$BUILD_TOOLS/dexdump" "$BUILD_DIR/classes.dex" \
  | grep -E "Class descriptor|native(Start|Surface|Touch|Key|Close)'" \
  | sed 's/^/  /'

echo "embed  base64 dex -> src-born/apk.born"
python3 - "$BUILD_DIR/classes.dex" "$APK_BORN" <<'PYEOF'
import base64
import hashlib
import sys

dex_path, apk_born_path = sys.argv[1], sys.argv[2]
dex = open(dex_path, "rb").read()
b64 = base64.b64encode(dex).decode("ascii")
chunks = [b64[i:i + 96] for i in range(0, len(b64), 96)]
lines = []
lines.append("// classes.dex for com.born.BornActivity: %d bytes,"
             " sha256 %s" % (len(dex), hashlib.sha256(dex).hexdigest()))
lines.append("var apkShellDexB64 list str = [")
for i, chunk in enumerate(chunks):
    comma = "," if i < len(chunks) - 1 else ""
    lines.append('  "%s"%s' % (chunk, comma))
lines.append("]")
block = "\n".join(lines)

src = open(apk_born_path).read()
begin = "// BEGIN GENERATED SHELL DEX"
end = "// END GENERATED SHELL DEX"
i = src.index(begin)
j = src.index(end)
head_end = src.index("\n", i) + 1
new_src = src[:head_end] + block + "\n" + src[j:]
open(apk_born_path, "w").write(new_src)
print("  embedded %d dex bytes as %d base64 chars" % (len(dex), len(b64)))
PYEOF

echo "done. Rebuild the Born compiler to pick up the new shell."
