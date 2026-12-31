#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
TEMP_ROOT="$(cd "${TMPDIR:-/tmp}" && pwd -P)"
BUILD="$(mktemp -d "$TEMP_ROOT/be-android-XXXXXXXX")"
[[ "$(cd "$BUILD" && pwd -P)" == "$TEMP_ROOT"/be-android-???????? ]] || exit 2
trap 'rm -rf -- "$BUILD"' EXIT
CXX="${CXX:-clang++}"
JAVA_HOME="${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}"
A=android/app/src/main/cpp
S=native/shared/android_compat
flags=(-std=c++20 -UNDEBUG -pthread -g -I"$A" -I"$S" -I"$S/include" -Inative/shared/host -Inative/tests/android_rebuild/stubs)

run_startup() {
    "$CXX" "${flags[@]}" native/tests/android_rebuild/startup_policy_test.cpp -o "$BUILD/startup"
    "$BUILD/startup"
}

run_input() {
    "$CXX" "${flags[@]}" native/tests/android_rebuild/input_test.cpp "$S/android_win32.cpp" "$S/android_frame.cpp" -ldl -o "$BUILD/input"
    "$BUILD/input"
}

run_hooks() {
    "$CXX" "${flags[@]}" -Inative/shared/include native/tests/android_rebuild/hook_test.cpp "$A/core/hook_broker.cpp" -o "$BUILD/hooks"
    "$BUILD/hooks"
}

run_runtime() {
    "$CXX" "${flags[@]}" native/tests/android_rebuild/runtime_test.cpp "$A/core/runtime.cpp" native/tests/android_rebuild/log_stub.cpp -ldl -o "$BUILD/runtime"
    "$BUILD/runtime"
}

run_snapshot() {
    J="$A/../java/dev/betterendfield/next"
    javac -encoding UTF-8 -d "$BUILD/classes" "$J"/{RuntimeSnapshot,Text,UiLanguagePolicy}.java \
        android/app/src/testHost/java/dev/betterendfield/next/AppLanguage.java native/tests/android_rebuild/snapshot_test.java
    java -ea -cp "$BUILD/classes" dev.betterendfield.next.SnapshotTest
}

run_jni() {
    platform=linux
    library="$BUILD/libjni-isolation.so"
    case "$(uname -s)" in
      MINGW*|MSYS*) platform=win32; library="$BUILD/jni-isolation.dll";;
    esac
    "$CXX" "${flags[@]}" -fPIC -shared -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/$platform" native/tests/android_rebuild/jni_test.cpp -o "$library"
    javac -d "$BUILD/game" native/tests/android_rebuild/Loader.java
    javac -d "$BUILD/module" native/tests/android_rebuild/Bridge.java
    javac -d "$BUILD/runner" native/tests/android_rebuild/JniIsolationTest.java
    java -ea -Xcheck:jni -cp "$BUILD/runner" JniIsolationTest "$BUILD/game" "$BUILD/module" "$library"
}

run_syntax() {
    # Shared translation units must really compile on the Android branch of the platform shim.
    for source in native/modules/{camera,ui,actions,model}/module.cpp; do
     "$CXX" "${flags[@]}" -D__ANDROID__ -Inative/shared/include -Inative/modules/ui -fsyntax-only "$source"
    done
    "$CXX" "${flags[@]}" -D__ANDROID__ -Inative/shared/include -Inative/modules/custom_model -I"$JAVA_HOME/include" -I"$JAVA_HOME/include/linux" -fsyntax-only "$A/native_bridge.cpp"
}

run_camera() {
    eiem=(-Inative/modules/camera/eiem -Inative/modules/camera/eiem/upstream -Inative/modules/camera/eiem/compat)
    objects=()
    for source in native/modules/camera/eiem/eiem_body.cpp native/modules/camera/eiem/eiem_slot{0,1,2,3}.cpp; do
     object="$BUILD/$(basename "$source").o"
     "$CXX" "${flags[@]}" "${eiem[@]}" -D__ANDROID__ -fno-char8_t -Inative/shared/include -c "$source" -o "$object"
     objects+=("$object")
    done
    "$CXX" "${flags[@]}" -D__ANDROID__ -Inative/shared/include -Inative/modules/ui native/tests/android_rebuild/camera_test.cpp "${objects[@]}" native/shared/host/pose_lease.cpp "$S/android_win32.cpp" "$S/android_frame.cpp" -ldl -o "$BUILD/camera"
    "$BUILD/camera"
}

run_ui() {
    test=$1
     "$CXX" "${flags[@]}" -D__ANDROID__ -Inative/shared/include -Inative/modules/ui "native/tests/android_rebuild/${test}_test.cpp" "$S/android_win32.cpp" "$S/android_frame.cpp" "$S/touch_input_android.cpp" -ldl -o "$BUILD/$test"
     "$BUILD/$test"
}

run_pc_mouse_state() {
    "$CXX" "${flags[@]}" native/tests/android_rebuild/pc_mouse_state_test.cpp -o "$BUILD/pc_mouse_state"
    "$BUILD/pc_mouse_state"
}

# Isolate failures: JVM fixtures, JNI and independent native adapters each
# report an outcome even if another compiler or dependency is unavailable.
failed=0
groups=(startup input hooks runtime snapshot jni syntax camera ui_layout ui_mouse_diagnostics ui_pc_mouse_runtime pc_mouse_state)
if (($#)); then groups=("$@"); fi
for group in "${groups[@]}"; do
    echo "RUN Android $group"
    set +e
    (
        set -e
        case "$group" in
            ui_layout|ui_mouse_diagnostics|ui_pc_mouse_runtime) run_ui "$group";;
            startup|input|hooks|runtime|snapshot|jni|syntax|camera|pc_mouse_state) "run_$group";;
            *) echo "Unknown Android test group: $group" >&2; exit 2;;
        esac
    )
    result=$?
    set -e
    if ((result)); then
        echo "FAIL Android $group (exit $result)" >&2
        failed=1
    else
        echo "PASS Android $group"
    fi
done
exit "$failed"
