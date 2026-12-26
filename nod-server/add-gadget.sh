#!/bin/sh
# Adds gadget support to a self-hosted Nod server that runs from its source code.
#
#   sh add-gadget.sh NOD_FOLDER [ADDRESS]    add it, or change the address
#   sh add-gadget.sh NOD_FOLDER --undo       take it out again
#
# NOD_FOLDER is the folder "git clone" made. ADDRESS is what gadgets will use,
# such as https://nod.example.com. Without it, Nod's own public address is used.
# Your chats, memory and keys are not touched.
set -eu
umask 077 # the settings file holds keys

say() { printf '%s\n' "$*"; }
stop() { printf 'Stopped: %s\n' "$*" >&2; exit 1; }

here=$(cd "$(dirname "$0")" && pwd)
patch="$here/nod-gadget.patch"
[ $# -ge 1 ] || { sed -n '2,9s/^# \{0,1\}//p' "$0"; exit 1; }
[ -f "$patch" ] || stop "nod-gadget.patch is missing. Download the whole Nod-Gadget repository."
nod=$(cd "$1" 2>/dev/null && pwd) || stop "there is no folder $1"
host="$nod/deployment/self-host"
app="$nod/public/gadget-app"
env="$host/.env"
[ -f "$nod/src/server/access.ts" ] || stop "$nod is not Nod's source code. See docs/SETUP.md, step 2."
[ -f "$env" ] || stop "no $env. Set Nod up first with: cd $host && sh setup.sh"
command -v git >/dev/null || stop "install Git first."
docker compose version >/dev/null 2>&1 || stop "Docker with Compose is not available here."
cd "$nod"

restart() {
  say "Building and restarting Nod. The first time takes a few minutes..."
  (cd "$host" && docker compose up -d --build --wait server)
}
# Which add-on is in Nod now: this one, or an older one from this repository's history?
old=$(mktemp)
trap 'rm -f "$old"' EXIT
added() {
  cp "$patch" "$old"
  git apply --reverse --check "$old" 2>/dev/null && return
  for commit in $(git -C "$here" log --format=%H -- nod-gadget.patch 2>/dev/null); do
    git -C "$here" show "$commit:./nod-gadget.patch" >"$old" 2>/dev/null || continue
    git apply --reverse --check "$old" 2>/dev/null && return
  done
  return 1
}

if [ "${2:-}" = --undo ]; then
  added || stop "the gadget add-on is not in this folder, or its files were changed since."
  git apply --reverse "$old"
  rm -rf "$app"
  restart
  say "Done. Gadget support is gone from Nod."
  exit 0
fi

read_env() { sed -n "s/^$1=//p" "$env" | tail -n 1; }
address=${2:-$(read_env NOD_GADGET_URL)}
if [ -z "$address" ]; then
  address=$(read_env NOD_PUBLIC_URL)
  case "$address" in https://*) ;; *) stop "give the address gadgets should use, such as https://nod.example.com. See docs/SETUP.md, step 1." ;; esac
fi
address=${address%/}
printf '%s' "$address" | grep -Eq '^https?://[A-Za-z0-9.-]+(:[0-9]+)?$' ||
  stop "\"$address\" is not a plain address. It should look like https://nod.example.com"
case "$address" in http://*) say "Note: http:// is not encrypted. Only use it inside your home network." ;; esac

if added && cmp -s "$old" "$patch"; then
  say "The gadget add-on is already there."
else
  older=
  if added; then
    older=yes
    git apply --reverse "$old"
  fi
  if ! git apply --check "$patch" 2>/dev/null; then
    [ -z "$older" ] || (umask 022 && git apply "$old")
    stop "this version of Nod does not match the add-on (made for Nod 0.11.4 and the source of December 26, 2026), so nothing was changed. See \"If the add-on does not fit\" in docs/SETUP.md."
  fi
  (umask 022 && git apply "$patch")
  say "Added the gadget files."
fi

# The phone apps become part of Nod, so that you can download them from there and
# the Android app can update itself.
rm -rf "$app.new"
mkdir -p "$app.new"
got=yes
for file in version.json nod-gadget.apk nod-gadget.ipa; do
  curl -fsSL -m 300 -o "$app.new/$file" "https://github.com/chartmann1590/Nod-Gadget/releases/latest/download/$file" || got=
done
if [ -n "$got" ]; then
  chmod -R a+rX "$app.new"
  rm -rf "$app"
  mv "$app.new" "$app"
  say "Added the phone apps."
else
  rm -rf "$app.new"
  say "Could not download the phone apps. The Devices page will link to GitHub instead."
fi

cp -p "$env" "$env.before-gadget"
awk '!/^NOD_GADGET_URL=/' "$env.before-gadget" >"$env.new"
printf 'NOD_GADGET_URL=%s\n' "$address" >>"$env.new"
cat "$env.new" >"$env" # keeps the file's owner and permissions
rm -f "$env.new"

restart

code=$(curl -s -o /dev/null -m 20 -w '%{http_code}' "$address/api/gadget/poll" || true)
if [ "$code" = 401 ]; then
  say "Done. Nod answers gadgets at $address"
  say "Next: in Nod, open Devices and choose Add device."
else
  say "Nod is running, but $address does not reach it yet (answer: $code)."
  say "Check the address, or finish step 1 of docs/SETUP.md, then run this again."
fi
