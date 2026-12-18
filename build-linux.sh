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
qt_args=()
tests=OFF
case "$target" in
    tests)
        gui=OFF
        tests=ON
        ;;
    cli)
        gui=OFF
        output_dir+="-CLI"
        ;;
    gui)
        gui=ON
        qt_root=${QT6_HOME_LINUX:-}
        if [[ -z $qt_root && -d $HOME/Qt ]]; then
            qt_root=$(find "$HOME/Qt" -maxdepth 2 -name gcc_64 -type d | sort -V | tail -n 1)
        fi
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
    cmake --build "$build_dir" --target wavequench_cli wavequench_audio_tests wavequench_event_tests wavequench_action_tests wwiser_tests
    ctest --test-dir "$build_dir" --output-on-failure --no-tests=error
    exit 0
fi
cmake --build "$build_dir"
cmake --install "$build_dir" --prefix "$output_dir" "${install_args[@]}"
printf '\nBuild ready: %s\n' "$output_dir"
