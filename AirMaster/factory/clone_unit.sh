#!/bin/sh
# SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
# Copyright David Lewis
#
# Copies one AirMaster unit's settings to another, for a board that replaces one in service:
# the name, the pinned water pair and the four offsets. WiFi, the password, the LED level,
# MQTT and extra probes stay as the new unit has them. The ROMs are stored whether or not the
# probes are on the new unit's bus, so this runs on the bench before the swap.
#
#   sh clone_unit.sh <from> <to>        e.g. sh clone_unit.sh 10.0.0.184 10.0.0.192
#
# It asks for the new unit's password and shows the change before making it.
set -eu
[ $# -eq 2 ] || { echo "usage: $0 <from-host> <to-host>" >&2; exit 2; }
FROM=$1 TO=$2
JAR=$(mktemp) ; trap 'rm -f "$JAR"' EXIT

info() { curl -sf -m 8 "http://$1/api/info"; }
ARGS=$(info "$FROM" | python3 -c '
import json, sys
i = json.load(sys.stdin)
out = ["name=" + i["name"]]
rom = {p["role"]: p["rom"] for p in i.get("probes", [])}
if not i.get("by_order") and "sup" in rom and "ret" in rom:
    out += ["romsup=" + rom["sup"], "romret=" + rom["ret"]]
out += ["off%s=%.3f" % (k, v) for k, v in i["offsets"].items()]
print("\n".join(out))')
echo "From $FROM to $TO ($(info "$TO" | python3 -c 'import json,sys; i=json.load(sys.stdin); print(i["serial"], i["name"])')):"
echo "$ARGS" | sed 's/^/  /'
printf "Password of %s, or Ctrl-C to stop: " "$TO"
stty -echo; read -r PW; stty echo; echo
printf %s "$PW" | curl -sf -m 8 -c "$JAR" -H 'X-AirMaster: 1' --data-urlencode password@- "http://$TO/api/login" >/dev/null \
  || { echo "login refused" >&2; exit 1; }
set --
OLDIFS=$IFS; IFS='
'
for a in $ARGS; do set -- "$@" --data-urlencode "$a"; done
IFS=$OLDIFS
curl -sf -m 8 -b "$JAR" -H 'X-AirMaster: 1' "$@" "http://$TO/api/unit"; echo
curl -sf -m 8 -b "$JAR" -H 'X-AirMaster: 1' -X POST "http://$TO/api/logout" >/dev/null || true
echo "Now on $TO:"
info "$TO" | python3 -c 'import json,sys; i=json.load(sys.stdin); print(" ", i["name"], i["offsets"], [(p["role"], p["rom"]) for p in i.get("probes", [])], "by_order", i["by_order"])'
echo "The host name follows the new name after a restart."
