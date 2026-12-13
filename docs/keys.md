# Link keys (wfb-ng)

wfb-ng encrypts and authenticates every packet with a key pair: `drone.key` on the air unit (`/etc/drone.key`) and `gs.key` on the ground station. The two must belong to the same pair, or the ground station receives nothing.

## The default key

rkfpv images ship **OpenIPC's default key pair**, the same files OpenIPC puts on its cameras and ground stations (`drone.key` md5 `24767056dc165963fe6db7794aee12cd`). That is why PixelPilot, the OpenIPC ground station images and `gs/gs_start.sh` work without any setup.

The default key is public: it is in OpenIPC's source code. With it, your link is **not private and not protected**:

- anyone with an OpenIPC-compatible ground station on your channel can **watch** your video;
- anyone who can transmit on your channel with the default key can **spoof** packets to the air unit (telemetry to your flight controller) and to your ground station (fake video or OSD), and anyone can **jam** the channel (no key protects against plain jamming).

### Commands over the radio link are off by default

The air unit can take `fpv` commands from the ground station over wfb-ng (`remote_enabled`, Telemetry tab; `gs/fpv_air.py`). With a public key, anyone in range could send them too, so:

- `remote_enabled` is **off** (`false`) by default;
- turning it on while the default key is installed shows a warning (in the web configurator and in the `fpv set` output);
- even when on, the air unit accepts only these commands over the radio: `get`, `status`, `log`, `set`, `restart`, `version`, `schema`, `dvr status|start|stop|list`, `blackbox status`, `iq status|list`. Formatting the card, deleting recordings, installing IQ files, the self-tests, boot mode, hotspot and reset are refused over the radio; use USB or the hotspot for those.

Note that `set` is on the list: with the default key, someone else could still change your settings (channel, TX power, ...) if you turn radio commands on. Turn them on only with your own key pair.

That is fine for bench tests and most hobby flying with radio commands off. Use your own key pair if it matters to you, for example at a busy field, when you turn radio commands on, or when you control the aircraft through the link.

## Using your own key pair

1. **Make a pair** with wfb-ng's `wfb_keygen`, on any Linux computer. On an OpenIPC or Radxa ground station it is already installed; in this repo `gs/build.sh` builds it as `gs/build/wfb/wfb_keygen`.

   ```sh
   wfb_keygen        # writes gs.key and drone.key in the current directory
   ```

   Keep both files private. Never commit them to a repository.

2. **Air unit**: copy `drone.key` to `/etc/drone.key` on the board and restart the link. With the board on USB (debug mode):

   ```sh
   adb shell 'mount -o remount,rw / 2>/dev/null; true'
   adb push drone.key /etc/drone.key
   adb shell 'chmod 600 /etc/drone.key; sync; reboot'
   ```

3. **Ground station**: install `gs.key` where your ground station reads it:
   - PixelPilot: settings, select the `gs.key` file;
   - OpenIPC / Radxa ground station images: `/etc/gs.key`, then restart wfb;
   - `gs/gs_start.sh`: pass the path as the second argument (`sudo gs/gs_start.sh 161 /path/to/gs.key`).

The key survives `fpv reset`, `fpv set` and `luckfox/push-update.sh`. **Flashing a new image puts the default key back**: copy your `drone.key` again afterwards, or build your own image with it (below).

To go back to the default, copy OpenIPC's `drone.key` back the same way, or reflash.

## Building an image with your own key

```sh
DRONE_KEY=/path/to/drone.key luckfox/mkoverlay.sh
```

`mkoverlay.sh` prints which key went into the image. Do not share an image built with your own key: anyone who has the image has the key.
