# MustardOS emulator (RG35XX H)

Runs an unmodified MustardOS release image for the Anbernic RG35XX H under QEMU, with the
real muOS boot, frontend, input stack and apps, so apps can be developed and tested without
the handheld.

```mermaid
flowchart LR
  kb[Host keyboard / gamepad] --> vkbd[virtio keyboard]
  vkbd --> inputd[emu-inputd]
  inputd -->|uinput: muOS-Input-Source, axp2202-pek| muinput[muinput]
  muinput --> keys[muOS-Keys] --> apps[muxfrontend / apps]
  apps -->|SDL2 muosfb driver| fb[/dev/fb0/] --> gpu[virtio-gpu window]
```

## What is emulated

| Device part | In the emulator |
| --- | --- |
| H700 SoC | QEMU `virt`, 4x Cortex-A53, 1 GiB |
| SD card | the release image as a real SD card (`mmcblk0`), grown to 16 GiB, with writes going to a qcow2 overlay |
| Kernel | Linux 6.12 LTS with everything built in (`kernel/emu.config`) |
| Display | virtio-gpu as `/dev/fb0`, 640x480 |
| GPU (Mali) | by default none; SDL2 is replaced by the same version (2.28.5) with a framebuffer video driver, forced software renderer, premultiplied-alpha blending and muOS's joystick button order (`sdl/muosfb.patch`). With `GPU=virgl`, OpenGL ES 3.2 through the host GPU (see [GPU mode](#gpu-mode)) |
| Buttons and sticks | `emu-inputd` recreates the device's `muOS-Input-Source` gpio-keys node (buttons, D-pad, both sticks) and power key |
| Rumble | no motor; `emu-inputd` prints `rumble on` / `rumble off` on the terminal running `run.sh` |
| Battery | kernel test power supply renamed to `axp2202-battery` / `axp2202-usb`; set it with `scripts/battery.sh` |
| Audio | Intel HDA into the host sound server (`AUDIO=pa` by default); QEMU's virtio-sound sometimes stalls, which hangs muOS apps when they close audio |
| Wi-Fi | none; wired QEMU user networking on `eth0` (internet works, the Wi-Fi UI does not) |
| Bluetooth | none; muOS's Bluetooth init is replaced by a stub that reports it unavailable |

Nothing in the firmware is patched on disk. A small initramfs mounts the rootfs, copies the
emulator payload to `/opt/emu`, starts `emu-inputd`, then hands over to muOS's own `/sbin/init`.
It bind-mounts three files over the stock ones:

- the framebuffer `libSDL2` (in GPU mode it goes into the `/usr/lib` overlay with Mesa instead);
- a stub `S75bluetooth.sh`, because the real one waits about 13 s for Wi-Fi and Bluetooth chips
  that don't exist before muOS starts its frontend;
- `device/config/audio/pf_internal`, naming the Intel HDA sink so PipeWire doesn't wait 3 s for
  the H700 codec.

Because of the stub, **Information > System Details** reports the system scripts as modified.

## Setup

Needs Docker (for the cross toolchain), `qemu-system-aarch64`, `sfdisk` and Python 3.

```sh
./build.sh                                                   # kernel, SDL2, Mesa, guest helpers (~6 min)
./build.sh qemu                                              # optional patched QEMU, see below (~1 min)
scripts/mkimage.sh ~/Downloads/MustardOS_RG35XX-H_2606.0_ANDROMEDA-*.img.gz
scripts/run.sh                                               # opens a 640x480 window
```

Stock QEMU's SD card model hands data over one byte at a time, which limits the card to about
9 MB/s. `./build.sh qemu` builds QEMU 11.1.3 with `qemu/sd-block-transfers.patch`, which moves
whole blocks instead: about 87 MB/s, and boot to the frontend drops from about 16 s to 10 s.
It builds on the host, so it needs meson, ninja and QEMU's build dependencies (on Arch, the
`qemu` package's dependencies already provide the headers). `scripts/run.sh` uses it when
present; set `QEMU=qemu-system-aarch64` to use the system one.

The first boot runs the normal muOS installer: pick **Install**, keep **exFAT**, confirm, and
wait for the credits; it reboots into the main menu. The card image `state/sdcard.img` is only
read; the guest writes to `state/sdcard.qcow2` on top of it. Delete the `.qcow2` to go back to
the freshly made card, or delete both and rerun `mkimage.sh` for a factory-fresh device.

`scripts/run.sh --headless` runs without a window (use `scripts/qmp.py screenshot` to see it).
Shut down from the muOS power menu or with `scripts/qmp.py powerdown`, which runs muOS's own
power-off. Closing the window or killing QEMU works too, but muOS then shows an "Unexpected
Power Loss" notice on the next boot (dismiss with B). Other knobs (`AUDIO`, `PAD`, `SSH_PORT`, `MEM`, `SMP`,
`STATE`, `GPU`, `EXTRA_APPEND`) are listed at the top of `scripts/run.sh`. `STATE` points at another
card and socket directory, so a second VM can run alongside the first.

### GPU mode

```sh
GPU=virgl scripts/run.sh             # or with --headless
```

`GPU=virgl` gives the guest OpenGL ES 3.2 through the host GPU, so apps that need GLES
(PPSSPP, RetroArch's GL drivers, PortMaster GL ports) render. It uses `virtio-gpu-gl` with
virglrenderer on the host, so the host needs working OpenGL; `--headless` uses QEMU's
`egl-headless` display. The device's GPU stack is swapped out at boot, with nothing changed on the card:

- Mesa 26.3 (EGL, GBM, GLES 1/2/3, the virgl driver; built by `scripts/build-mesa.sh`) is laid
  over `/usr/lib` with a read-only overlay, replacing the `libEGL`/`libGLESv2`/`libGLESv1_CM`
  symlinks to `libmali.so`. `/usr/lib` is read-only in this mode.
- SDL2 uses its KMSDRM driver instead of `muosfb`, and the frontend uses the GLES2 renderer as
  on the device. Apps asking for SDL's `mali` driver by name get KMSDRM.

Limits of GPU mode:

- Snapshots don't work: QEMU cannot migrate virgl state.
- KMSDRM needs DRM master, so only one process can drive the screen at a time. On the device
  several can draw to the framebuffer at once. To check GL from the shell while the frontend
  runs, `SDL_KMSDRM_REQUIRE_DRM_MASTER=0 /opt/emu/gltest` prints the driver strings without
  showing anything.
- QEMU cannot screendump a GL scanout, so `scripts/qmp.py screenshot` falls back to
  `/opt/emu/emu-shot` in the guest, which copies the screen back through the host share.
- Apps built against libmali-only EGL extensions, such as fbdev native windows, won't work on
  Mesa.
- Stock QEMU 11.1.3 segfaults on exit with `egl-headless`, after the card is closed.
  `qemu/egl-cleanup-order.patch` in the patched build fixes it.

## Controls

| Device | Keyboard |
| --- | --- |
| D-pad | arrow keys |
| A / B / X / Y | X / Z / S / A |
| L1 / R1 | Q / W |
| L2 / R2 | 1 / 2 |
| L3 / R3 | [ / ] |
| Left stick | I / J / K / L |
| Right stick | T / F / G / H |
| Start / Select | Enter / Right Shift or Backspace |
| Menu | Esc |
| Volume - / + | - / = |
| Power | End |

Face buttons follow the device's Nintendo layout (A on the right). A host gamepad can be passed
through with `PAD=/dev/input/by-id/<pad>-event-joystick scripts/run.sh`; its buttons map by
position and its sticks map to the device's sticks. Stick keys give full deflection. In the SDL window, Ctrl+Alt+G releases the keyboard grab.

## Developing apps

The host directory `share/` is mounted in the guest at `/mnt/host`. Apps live in
`/mnt/mmc/MUOS/application/<Name>/` (the SD card's ROMS partition).

```sh
cp dist/MyApp.muxapp share/
scripts/guest-sh.py 'cp /mnt/host/MyApp.muxapp /mnt/mmc/ARCHIVE/'
```

Then install it from **Applications > Archive Manager**, as on the device. For a faster loop,
`scripts/push-app.sh path/to/MyApp` copies an unpacked app folder into
`/mnt/mmc/MUOS/application/MyApp`; reopen Applications to see it.

Tools for driving the guest:

| Command | Does |
| --- | --- |
| `scripts/guest-sh.py 'cmd'` | runs a root shell command in the guest and prints its output |
| `scripts/guest-sh.py` | interactive root shell (Ctrl+] to leave) |
| `scripts/push-app.sh <dir>` | copies an unpacked app folder into Applications |
| `scripts/battery.sh 5 --charging` | sets the battery level and charger (`--unplugged` to remove it) |
| `scripts/snapshot.sh save menu` | saves the whole VM (`load`, `delete`, `list`); loading takes about a second |
| `scripts/qmp.py screenshot out.png` | saves the current screen |
| `scripts/qmp.py press x down ret` | taps keys (QEMU key names) |
| `scripts/qmp.py powerdown` | shuts muOS down cleanly |

Snapshots skip the boot: save one at the main menu once, then `load` it to start each test from
the same state. They live in `state/sdcard.qcow2`. Saving briefly unmounts `/mnt/host`, which
QEMU requires, so nothing in the guest may be using it at that moment.

muOS logs (`/opt/muos/log`) stream to `state/guest.log` on the host (`tail -f state/guest.log`).
On the first boot the emulator turns on muOS's debug logging and its SSH service, so
`ssh -p 2222 root@localhost` (password `root`) works without the web services menu. Turn either
off in muOS and it stays off.

## Limits

- No GPU by default: apps that need OpenGL ES (RetroArch's GL drivers, PortMaster GL ports,
  `libmustage` overlays) do not render unless started with `GPU=virgl`. Anything drawing through
  SDL2's 2D API or the framebuffer works in both modes.
- `SDL_Joystick*EventCodeById`, four functions muOS adds to its SDL2 fork, are not provided;
  only the bundled DraStic uses them.
- No Wi-Fi, Bluetooth, HDMI or LEDs. Rumble is only reported on the console.
- CPU speed doesn't match the device and isn't uniform. Integer work (CoreMark) runs an estimated
  twice as fast as an H700 on a fast host, while syscall-, fork- and page-fault-heavy work such as the
  boot scripts runs slower. The frontend starts about 10 s after `run.sh` with the patched QEMU,
  or 16 s with stock QEMU.

## License

MIT, see `LICENSE`. The patches apply to and are built into upstream code under its own terms:
`kernel/*.patch` modifies Linux (GPL-2.0), `sdl/` modifies SDL2 (zlib) and `qemu/*.patch`
modifies QEMU (GPL-2.0). GPU mode ships an unmodified Mesa build (MIT). MustardOS firmware is
not included.
