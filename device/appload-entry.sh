#!/bin/sh
# AppLoad entry point for rmweb (registered via exthome/appload/rmweb/external.manifest.json).
# The manifest asks for a window ("qtfb": true): AppLoad sets QTFB_KEY and rmweb draws into it while
# xochitl keeps running. AppLoad spawns apps as CHILDREN of xochitl, so a xochitl restart would
# kill us with its cgroup and leave the /usr/libexec overlay mounted. An independent systemd scope
# lets the launcher clean up. It also covers full-screen mode ("qtfb": false), where the launcher
# itself stops xochitl. --scope execs in place, so AppLoad's X still signals the launcher.
set -u
# xochitl opens its display lock without close-on-exec, so every app it starts inherits it. We outlive
# xochitl (own scope): if it ever crashed, our copy would keep the lock held, each restart would fail
# with "Failed to initialize SWTCON", and the start limit would end in an emergency reboot. Let go first.
for f in /proc/$$/fd/*; do
  case "$(readlink "$f" 2>/dev/null)" in
    /tmp/epd.lock|/tmp/epframebuffer.lock|/dev/dri/*) eval "exec ${f##*/}>&-" ;;
  esac
done
R="${RMWEB_ROOT:-/home/root/rmweb}"
# A link tapped in a PDF or in KOReader arrives as the first argument (device/xochitl/rmweb-open.qmd). It is untrusted:
# take one http(s) address and nothing else (rmweb's second argument would be a file to write).
case "${1:-}" in
  [Hh][Tt][Tt][Pp]://?*|[Hh][Tt][Tt][Pp][Ss]://?*) set -- "$1" ;;
  *) set -- ;;
esac
# rmweb is open already: device/xochitl/rmweb-open.qmd has brought its window to the front and only wants the
# address passed on. Never start anything here: without a window of its own, rmweb would stop xochitl.
if [ -n "${RMWEB_HANDOVER:-}" ]; then
  L="$R/.lock"
  { [ $# = 1 ] && kill -0 "$(cat "$L/pid" 2>/dev/null)" 2>/dev/null; } || exit 1
  printf '%s\n' "$1" > "$L/open.new" && mv "$L/open.new" "$L/open"
  exit
fi
if command -v systemd-run >/dev/null 2>&1; then
  exec systemd-run --unit=rmweb-appload --scope --quiet "$R/rmweb" "$@"
fi
# Fallback without systemd-run: run directly — xochitl's stop will kill us, but the
# launcher's TERM trap still restarts xochitl, so the device never strands on a blank panel.
exec "$R/rmweb" "$@"
