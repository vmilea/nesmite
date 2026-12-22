# Sourced by the scripts that build. A build name is a preset of CMakePresets.json (the PC builds),
# or else a firmware name (MITE_BUILD, see src/platform/pico/build_name.cmake).

# Configures the named build in the given folder, passing on the other arguments
configure_build() {
    _name=$1
    _dir=$2
    shift 2
    if grep -q "\"name\": \"$_name\"" CMakePresets.json; then
        cmake --preset "$_name" -B "$_dir" "$@"
    else
        cmake -S . -B "$_dir" -G Ninja -DMITE_BUILD="$_name" "$@"
    fi
}
