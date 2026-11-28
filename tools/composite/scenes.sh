# Sourced by the scripts that judge pictures, with $root the repo: captures a game frame per scene of
# the test plan's scenes list (scripts/test_plan.py), as raw colors. A scene is a line of the list: the
# game's file name, the scene's name, the frame and the input that reaches it.
# $1: mite_headless, $2: where to put them.
capture_scenes()
{
    scenes=$("$root/scripts/test_plan.py" scenes)
    [ -n "$scenes" ] || { echo "No scenes to capture"; return 1; }
    printf '%s\n' "$scenes" | (cd "$root/../mite_run" && while IFS='|' read -r rom name frame input; do
        "$1" "$rom" --frames "$((frame + 1))" --input "$input" --capture-colors "$frame" "$2/$name.colors" > /dev/null 2>&1 || true
        [ -s "$2/$name.colors" ] || { echo "No frame for $name"; exit 1; }
    done)
}
