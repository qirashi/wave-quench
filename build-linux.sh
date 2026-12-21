#!/usr/bin/env bash
set -euo pipefail

mode=${1:-release}
target=${2:-cli}
if (( $# > 2 )); then
    echo "Usage: bash build-linux.sh [release|debug] [cli|gui|tests]" >&2
    exit 1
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
# Keep the existing CLI cache and reuse its common objects for GUI and tests.
build_dir="$source_dir/build/linux-$mode-cli"
output_dir="$source_dir/WaveQuench-Linux-$config"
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
    wavequench_workspace_tests wavequench_project_tests wwiser_tests)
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
        output_dir+="-CLI"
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
