#!/usr/bin/env bash
set -euo pipefail

choose_build() {
    local key=''
    printf '[0/Enter] - [Linux GUI Release]\n\n'
    printf 'Linux GUI: [0] Release  [1] Debug\n'
    printf 'Linux CLI: [2] Release  [3] Debug\n\n'
    printf '> '
    if [[ -t 0 ]]; then
        IFS= read -r -s -n 1 key || true
        if [[ -z $key || $key == $'\n' || $key == $'\r' ]]; then
            printf '0\n'
            key=0
        else
            printf '%s\n' "$key"
        fi
    else
        IFS= read -r key || true
        key=${key//$'\r'/}
        key=${key//[[:space:]]/}
        [[ -z $key ]] && key=0
    fi
    case "$key" in
        0) mode=release; target=gui ;;
        1) mode=debug; target=gui ;;
        2) mode=release; target=cli ;;
        3) mode=debug; target=cli ;;
        *)
            echo '[ERROR] Choose a number from 0 to 3.' >&2
            exit 1
            ;;
    esac
}

if (( $# == 0 )); then
    choose_build
elif (( $# > 2 )); then
    echo "Usage: bash build-linux.sh [release|debug] [cli|gui|tests]" >&2
    exit 1
else
    mode=${1:-release}
    target=${2:-cli}
fi
install_args=()
case "$mode" in
    release)
        config=Release
        install_args=(--strip)
        ;;
    debug) config=Debug ;;
    *)
        echo "Usage: bash build-linux.sh [release|debug] [cli|gui|tests]" >&2
        exit 1
        ;;
esac

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
case "$(uname -m)" in
    x86_64|amd64) arch=x64 ;;
    aarch64|arm64) arch=arm64 ;;
    *) arch=$(uname -m) ;;
esac
# Keep the existing CLI cache and reuse its common objects for GUI and tests.
build_dir="$source_dir/build/linux-$mode-cli"
output_dir="$source_dir/dist/linux-$arch-$target-$mode"
find_qt_root() {
    local root=${QT6_HOME_LINUX:-}
    if [[ -z $root && -d $HOME/Qt ]]; then
        root=$(find "$HOME/Qt" -maxdepth 2 -name gcc_64 -type d | sort -V | tail -n 1)
    fi
    printf '%s' "$root"
}

has_system_qt6() {
    compgen -G '/usr/lib*/cmake/Qt6/Qt6Config.cmake' >/dev/null ||
        compgen -G '/usr/lib*/*/cmake/Qt6/Qt6Config.cmake' >/dev/null ||
        [[ -f /usr/share/cmake/Qt6/Qt6Config.cmake ]]
}

qt_args=()
tests=OFF
test_targets=(wavequench_cli wavequench_audio_tests wavequench_event_tests wavequench_action_tests
    wavequench_workspace_tests wavequench_project_tests wavequench_utility_tests wwiser_tests)
case "$target" in
    tests)
        tests=ON
        qt_root=$(find_qt_root)
        if [[ -n $qt_root ]]; then
            gui=ON
            qt_args=(-U 'Qt6*_DIR' "-DQt6_ROOT=$qt_root")
            test_targets+=(wavequench_gui_tests)
        elif has_system_qt6; then
            gui=ON
            test_targets+=(wavequench_gui_tests)
        else
            gui=OFF
        fi
        ;;
    cli)
        gui=OFF
        ;;
    gui)
        gui=ON
        qt_root=$(find_qt_root)
        qt_args=(-U 'Qt6*_DIR' "-DQt6_ROOT=$qt_root")
        ;;
    *)
        echo "Usage: bash build-linux.sh [release|debug] [cli|gui|tests]" >&2
        exit 1
        ;;
esac

cmake -S "$source_dir" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE="$config" \
    -DWAVEQUENCH_BUILD_GUI="$gui" -DWAVEQUENCH_BUILD_TESTS="$tests" "${qt_args[@]}"
if [[ $target == tests ]]; then
    cmake --build "$build_dir" --target "${test_targets[@]}"
    ctest --test-dir "$build_dir" --output-on-failure --no-tests=error
    exit 0
fi
cmake --build "$build_dir"
cmake --install "$build_dir" --prefix "$output_dir" "${install_args[@]}"
printf '\nBuild ready: %s\n' "$output_dir"
