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
| SD card | the release image as a real SD card (`mmcblk0`), grown to 16 GiB |
| Kernel | Linux 6.12 LTS with everything built in (`kernel/emu.config`) |
| Display | virtio-gpu as `/dev/fb0`, 640x480 |
| GPU (Mali) | none; SDL2 is replaced by the same version (2.28.5) with a framebuffer video driver, forced software renderer, premultiplied-alpha blending and muOS's joystick button order (`sdl/muosfb.patch`) |
| Buttons | `emu-inputd` recreates the device's `muOS-Input-Source` gpio-keys node and power key |
| Battery | kernel test power supply renamed to `axp2202-battery` / `axp2202-usb` |
| Audio | Intel HDA into the host sound server (`AUDIO=pa` by default); QEMU's virtio-sound sometimes stalls, which hangs muOS apps when they close audio |
| Wi-Fi | none; wired QEMU user networking on `eth0` (internet works, the Wi-Fi UI does not) |

Nothing in the firmware is patched on disk. A small initramfs mounts the rootfs, copies the
emulator payload to `/opt/emu`, bind-mounts the framebuffer `libSDL2` over the stock one, starts
`emu-inputd`, then hands over to muOS's own `/sbin/init`.

## Setup

Needs Docker (for the cross toolchain), `qemu-system-aarch64`, `sfdisk` and Python 3.

```sh
./build.sh                                                   # kernel, SDL2, guest helpers (~5 min)
scripts/mkimage.sh ~/Downloads/MustardOS_RG35XX-H_2606.0_ANDROMEDA-*.img.gz
scripts/run.sh                                               # opens a 640x480 window
```

The first boot runs the normal muOS installer: pick **Install**, keep **exFAT**, confirm, and
wait for the credits; it reboots into the main menu. The card lives in `state/sdcard.img`;
delete it and rerun `mkimage.sh` for a factory-fresh device.

`scripts/run.sh --headless` runs without a window (use `scripts/qmp.py screenshot` to see it).
Shut down from the muOS power menu; killing QEMU works but muOS shows an "Unexpected Power Loss"
notice on the next boot (dismiss with B). Other knobs (`AUDIO`, `PAD`, `SSH_PORT`, `MEM`, `SMP`,
`STATE`, `EXTRA_APPEND`) are listed at the top of `scripts/run.sh`. `STATE` points at another
card and socket directory, so a second VM can run alongside the first.

## Controls

| Device | Keyboard |
| --- | --- |
| D-pad | arrow keys |
| A / B / X / Y | X / Z / S / A |
| L1 / R1 | Q / W |
| L2 / R2 | 1 / 2 |
| L3 / R3 | [ / ] |
| Start / Select | Enter / Right Shift or Backspace |
| Menu | Esc |
| Volume - / + | - / = |
| Power | End |

Face buttons follow the device's Nintendo layout (A on the right). A host gamepad can be passed
through with `PAD=/dev/input/by-id/<pad>-event-joystick scripts/run.sh`; its buttons map by
position. In the SDL window, Ctrl+Alt+G releases the keyboard grab.

## Developing apps

The host directory `share/` is mounted in the guest at `/mnt/host`. Apps live in
`/mnt/mmc/MUOS/application/<Name>/` (the SD card's ROMS partition).

```sh
cp dist/MyApp.muxapp share/
scripts/guest-sh.py 'cp /mnt/host/MyApp.muxapp /mnt/mmc/ARCHIVE/'
```

Then install it from **Applications > Archive Manager**, as on the device. For a faster loop,
copy an unpacked app folder straight into `/mnt/mmc/MUOS/application/` and reopen Applications.

Tools for driving the guest:

| Command | Does |
| --- | --- |
| `scripts/guest-sh.py 'cmd'` | runs a root shell command in the guest and prints its output |
| `scripts/guest-sh.py` | interactive root shell (Ctrl+] to leave) |
| `scripts/qmp.py screenshot out.png` | saves the current screen |
| `scripts/qmp.py press x down ret` | taps keys (QEMU key names) |

Port 2222 on the host forwards to guest port 22 for when SSH is enabled in muOS web services.

## Limits

- No GPU: apps that need OpenGL ES (RetroArch's GL drivers, PortMaster GL ports, `libmustage`
  overlays) do not render. Anything drawing through SDL2's 2D API or the framebuffer works.
- `SDL_Joystick*EventCodeById`, four functions muOS adds to its SDL2 fork, are not provided;
  only the bundled DraStic uses them.
- No Wi-Fi, Bluetooth, HDMI, rumble, LEDs or analog sticks.
- TCG emulation is slower than the device for CPU-heavy work, but the UI is responsive.

## License

MIT, see `LICENSE`. The patches apply to and are built into upstream code under its own terms:
`kernel/*.patch` modifies Linux (GPL-2.0) and `sdl/` modifies SDL2 (zlib). MustardOS firmware
is not included.
