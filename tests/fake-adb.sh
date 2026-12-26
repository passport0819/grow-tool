#!/bin/sh
# Stands in for adb in tests: a phone kept in the folder $FAKE, whose app is the
# file "app" ("open" or "closed"). As the real one does, it joins the words of
# a command with spaces and gives them to a shell on the phone, so quotes that
# are to count there have to be in the words. run-as works only with the open app.
set -u
echo "$*" >> "$FAKE/log"
[ "$1" = devices ] && { cat "$FAKE/devices"; exit 0; }
# The file "unplug": the cable is pulled at the first file, and put back when
# someone waits for it.
[ "$3" = wait-for-device ] && { rm -f "$FAKE/gone"; exit 0; }
[ "$3" = exec-in ] && [ -f "$FAKE/unplug" ] && mv "$FAKE/unplug" "$FAKE/gone"
[ ! -f "$FAKE/gone" ] || exit 1
shift 2
what="$1"
shift
if [ "$what" = install ]; then
    for apk; do :; done
    cp "$apk" "$FAKE/app"
    exit
fi
mkdir -p "$FAKE/remote" "$FAKE/phone" "$FAKE/elsewhere"
stub() { printf '#!/bin/sh\n%s\n' "$2" > "$FAKE/remote/$1"; chmod +x "$FAKE/remote/$1"; }
# shellcheck disable=SC2016  # for the stub's own shell
stub run-as '[ "$(cat "$FAKE/app")" = open ] || exit 1; shift; cd "$FAKE/phone" && exec "$@"'
# shellcheck disable=SC2016
stub pm '[ ! -f "$FAKE/app" ] || echo package:x'
stub am 'exit 0'
stub dumpsys 'echo versionName=1.2.3'
cd "$FAKE/elsewhere" || exit 1
# The file "spoil" names the file that arrives empty.
if [ -f "$FAKE/spoil" ] && [ "$what" = exec-in ]; then
    case "$*" in *"$(cat "$FAKE/spoil")"*) exec </dev/null ;; esac
fi
command="$*"
# The end of the input ends the command: what stands behind a cat never runs.
case "$what $command" in
exec-in*"cat > "*"&&"*) command="${command%%&&*}'" ;;
esac
PATH="$FAKE/remote:$PATH" exec sh -c "$command"
