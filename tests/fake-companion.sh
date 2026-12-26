#!/bin/sh
# Stands in for phone-companion in the tests: a phone whose files lie beside it.
cd "$(dirname "$0")" || exit 1
echo "$*" >> calls
[ -e slow ] && exec sleep 30
case "$2" in
album-json) cat album.json; [ ! -e away ] ;;
thumbs)
    if [ -e lost ]; then echo '{}'; exit 1; fi
    shift 4; out=''
    for id in "$@"; do
        if [ -e "phone/$id" ]; then cp "phone/$id" "cache/phone-companion/recent/$id.jpg"; out="$out,\"$id\": \"$PWD/cache/phone-companion/recent/$id.jpg\""; fi
    done
    echo "{${out#,}}" ;;
esac
