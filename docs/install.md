# Installing rmweb on the reMarkable Paper Pro

rmweb installs entirely under `/home/root/rmweb` (the only writable, OTA-surviving location). It makes
no persistent changes to `/etc` or the rootfs - while it runs, the launcher mounts a temporary overlay
over `/usr/libexec` (unmounted on exit) - and it never disables xochitl: it only stops it while the
browser is on screen and restarts it on exit.

## Install from a prebuilt archive (no toolchain needed)

`scripts/package.sh` produces a self-contained release tarball (`dist/rmweb-<version>.tar.gz`, ~110 MB -
it carries everything the stock OS doesn't provide, so no build tools are needed to install it - but
it does need the stock OS with its system Qt 6; verified on OS 3.28.x). Prebuilt
archives are attached to [GitHub Releases](https://github.com/exp78/rmweb/releases) - install v0.9.7
without any toolchain:

```sh
# 1. Download the archive from Releases and copy it to the tablet over USB:
scp rmweb-0.9.7.tar.gz root@10.11.99.1:/home/root/
# 2. Extract + wire up on the device (no toolchain here):
ssh root@10.11.99.1 'mkdir -p /home/root/rmweb \
  && gunzip -c /home/root/rmweb-0.9.7.tar.gz | tar -C /home/root/rmweb -xf - \
  && /home/root/rmweb/install.sh'
```

Upgrading: quit rmweb, remove the old tree (`rm -rf /home/root/rmweb`), then repeat the two steps
above. The user profile lives in `/home/root/.rmweb` and survives the reinstall (only `rmweb.log`,
kept in the app dir, is lost). To build the archive yourself instead:
`./scripts/build-wpeqt.sh && ./scripts/package.sh`, then the same two steps with `dist/rmweb-0.9.7.tar.gz`.

### OS 3.29

The published v0.9.7 archive does not start on OS 3.29 (`libicudata.so.74: cannot open shared object
file`, [issue #5](https://github.com/exp78/rmweb/issues/5)): that release replaced ICU 74 and
`libxml2.so.2` with newer, incompatible versions. Do not symlink the new files to the old names.
Repack the archive with the missing libraries instead (no SDK or Docker, about a minute):

```sh
./scripts/repack-release.sh rmweb-0.9.7.tar.gz     # writes dist/rmweb-0.9.7+os3.29.tar.gz
```

Then install that file as above. The libraries go into rmweb's own `lib/`; the system's stay untouched.
To check the result before installing, copy the tablet's `/usr/lib` and `/lib` to the computer and run
`./scripts/check-bundle-libs.py <unpacked bundle> --system <copy of /usr/lib> --system <copy of /lib>`.

### Rebuild only the app

`scripts/stage-from-release.sh <release.tar.gz> <wpewebkit-2.48.5.tar.xz>` prepares WebKit's headers and the
release's libraries, so `scripts/build-wpeqt.sh` can compile the app without building WebKit (needs the
`rmweb-sdk` image). Package it with `RMWEB_APP=build/rmweb-wpeqt scripts/repack-release.sh <release.tar.gz>`.

## Build + deploy from source (dev host)

Prereqs: a `linux/arm64` Docker engine (on macOS: colima + docker-buildx) and the reMarkable Yocto
SDK - see [toolchain/README.md](../toolchain/README.md). The WPE WebKit + Mesa build takes hours and
tens of GB of disk.

```sh
./scripts/fetch-sdk.sh                                 # download the SDK once
docker build -f toolchain/Dockerfile -t rmweb-sdk .    # cross-compile image
./scripts/build-wpe.sh deps && ./scripts/build-wpe.sh build   # WPE WebKit + Mesa (hours)
# Build the app and assemble + deploy the bundle straight to the device over USB-SSH:
./scripts/build-wpeqt.sh
./scripts/bundle.sh
# Wire it up on the device (idempotent):
ssh root@10.11.99.1 '/home/root/rmweb/install.sh'
```

## Running

- From the device shell:  `/home/root/rmweb/rmweb [URL]`
- From the home screen:    tap the **rmweb** icon in the AppLoad launcher (requires XOVI + AppLoad; see below).

**From the icon**, rmweb opens as an AppLoad window, like KOReader: xochitl keeps running, finger and pen
both work, and quitting (⏻ twice, or AppLoad's own X) just closes the window. PDF/EPUB downloads show up
in the library after xochitl's next start, or right away with the optional
[rm-librarian](https://github.com/rmitchellscott/rm-librarian) XOVI extension (it needs xovi-message-broker).

**From the shell**, the browser takes over the screen (xochitl is stopped), finger only. Tap the **⏻** button at the right of the toolbar
to quit - xochitl (your normal reMarkable UI) comes back automatically, WITH XOVI/AppLoad if they were
running. xochitl is restored on exit, crash, or a caught signal (the launcher traps EXIT/TERM/INT/HUP).
The one exception: SIGKILL (`kill -9`) to the launcher itself cannot be trapped - xochitl then stays
stopped (screen left black / on the frozen browser frame) until a reboot, which always restores it.

## Saved passwords

Off until you choose a PIN: Settings -> Saved passwords. rmweb then saves the logins you type and fills
them in on the same site. It asks for the PIN once each time you open it.

- Logins are kept in `vault.bin` in the profile, encrypted with AES-256-GCM under a key derived from the PIN.
- The PIN needs at least 6 characters. Use letters too: someone who copies the file can try PINs on
  their own computer, where the limit on wrong tries does not apply.
- After 5 wrong PINs you have to wait, 60 s at first and up to an hour.
- A forgotten PIN cannot be recovered. "Delete all saved passwords" lets you start again.
- Cookies are not covered: `cookies.sqlite`, which keeps you signed in to sites, is not encrypted.
- A `passwords.txt` from 0.9.7 or earlier is moved into the encrypted file when you choose a PIN, then erased.

## Saving pages to Readeck

Settings -> Save pages to Readeck, then type the address of your Readeck server (0.23 tested). Readeck's own
page opens: sign in and approve rmweb. A box button then appears in the toolbar; tapping it saves the page
on the screen, and the box shows a tick once Readeck has it.

- rmweb sends the text as it is in the browser, so articles you can read while signed in are saved in full.
  Your Readeck server fetches the pictures itself, so pictures that need a sign-in can be missing.
- In reader mode the original page is saved, not the reader view.
- `readeck.txt` in the profile holds an access key, not your password. The key is not encrypted. It can add,
  change and delete bookmarks but not read them. "Disconnect" withdraws it; you can also remove it in Readeck, in your profile.
- Without `https://` in front, an address is taken as https; a plain IP address is taken as http.

## Reader mode for some sites

A link tapped in a PDF opens in reader mode when its site is listed in `/home/root/.rmweb/reader-sites`, one
name per line (`example.com` also covers `www.example.com`). The Reader button shows the original page.

## Links in KOReader

When KOReader runs from AppLoad, `install.sh` adds a small KOReader plugin: tapping a web link in a book then
offers "Open in rmweb". KOReader stays open behind the browser. It needs the xovi-message-broker extension,
and works after the next `/home/root/xovi/start`. Close KOReader and all other AppLoad windows before that
command: with one open, xochitl can crash and the tablet reboots. If rmweb is already open, the link opens in
that window; the same goes for links tapped in a PDF. The plugin also hides "Add to Wallabag" as long as no Wallabag server is set up.

## Home-screen icon (optional, layer B: XOVI + AppLoad)

The icon needs the community extension stack on the device: **XOVI** (LD_PRELOAD hook framework) +
**AppLoad** (the rm-appload XOVI extension that adds a third-party-app launcher to the shell).
With XOVI present, `install.sh` registers rmweb automatically (manifest + icon land in
`/home/root/xovi/exthome/appload/rmweb/`). Without it, rmweb still runs from the shell (above).

Verified working on Paper Pro OS 3.28 (beta) on 2026-07-26:

```sh
# 1. XOVI bundle (aarch64, ships qt-resource-rebuilder + start/stock scripts):
#    https://github.com/asivery/rm-xovi-extensions/releases (xovi-aarch64.tar.gz)
scp xovi-aarch64.tar.gz root@10.11.99.1:/tmp/
ssh root@10.11.99.1 'tar -xzf /tmp/xovi-aarch64.tar.gz -C /home/root'

# 2. AppLoad: unzip the release, put appload.so into extensions.d.
#    https://github.com/asivery/rm-appload/releases
#    !! OS 3.28: the v0.5.3 release only supports <= 3.27 and crash-loops xochitl
#    ("Couldn't resolve the hashed identifier ... required by AppLoad hooks in main UI").
#    For 3.28 build appload.so from PR #59 (branch `3.28` of rmitchellscott/rm-appload);
#    xovi/make.sh builds fine inside this repo's rmweb-sdk docker image (qmake6 + rcc are in
#    /opt/rmpp-sdk/sysroots/aarch64-codexsdk-linux/usr/{bin,libexec}, XOVI_REPO=<xovi checkout>).
ssh root@10.11.99.1 'cp appload.so /home/root/xovi/extensions.d/'

# 3. REQUIRED once (and after each OS update): rebuild the QML hashtable, else AppLoad
#    crash-loops xochitl on 3.27+. Screen is blank for ~1-2 min, then it exits by itself.
ssh root@10.11.99.1 'echo | /home/root/xovi/rebuild_hashtable'

# 4. Start XOVI (tethered): restarts xochitl with the hooks; the AppLoad entry appears in the
#    shell sidebar with the rmweb icon inside. Re-run `install.sh` once to register the icon.
ssh root@10.11.99.1 '/home/root/rmweb/install.sh && /home/root/xovi/start'
```

XOVI is **tethered by design**: its systemd drop-in lives on a tmpfs, so a reboot always returns the
device to the stock shell (this is what makes a bad extension un-brickable). To get XOVI back after a
reboot, run `/home/root/xovi/start` over SSH again; `/home/root/xovi/stock` returns to stock without a
reboot. Do NOT wire XOVI into real autostart - that is the one path to a bootloop.

## After a firmware update (OTA)

The bundle under `/home/root/rmweb` survives OTA - and so do XOVI/AppLoad themselves (they live under
`/home/root`; an OTA only rewrites `/etc` + `/usr`). XOVI just has to be re-hooked against the new
xochitl: rebuild the QML hashtable and start XOVI again (steps 3-4 above - the new OS build's QML hashes
differ), then re-run the installer to re-assert the icon hook:

```sh
ssh root@10.11.99.1 '/home/root/rmweb/install.sh'
```

An OTA also restores the stock sleep/power-off images under `/usr/share/remarkable/` and leaves the
rootfs mounted read-only. If you customized `suspended.png`, keep a copy under `/home/root` (it
survives OTA) and restore it with `mount -o remount,rw /`, copy the file over, then
`mount -o remount,ro /`.

## Logs

Runtime output goes to `/home/root/rmweb/rmweb.log` (kept under `/home` so it survives a watchdog reboot).
