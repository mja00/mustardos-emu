# Roadmap

Ideas for making the emulator closer to a real RG35XX H. Each entry lists what differs from the
device today, the proposed approach, and rough effort.

Done (see README): 4 analog sticks, 6 rumble, 7 battery control, 8 clean power-off, 11 app push
script, 12 snapshots, 13 logs and SSH by default. Their numbers are kept so references stay valid.

## Fidelity gaps (an app can work here and break on the device)

### 1. GPU / OpenGL ES rendering

**Today:** SDL2 draws in software to `/dev/fb0`. Apps that need OpenGL ES (RetroArch GL
drivers, PortMaster GL ports, `libmustage` overlays) render nothing. The device has a Mali G31.

**Options:**

- virtio-gpu with virgl (`-device virtio-gpu-gl`, `-display ...,gl=on`), Mesa's virgl GLES
  driver cross-built for the guest's C library and shipped in the initramfs payload, and an
  SDL2 KMSDRM/EGL path instead of `muosfb`. Fast, but the most work.
- Mesa llvmpipe (software GLES) inside the guest. Simpler, slow under TCG; fine for menus
  and light 2D-in-GL apps.

**Effort:** large. **Payoff:** highest; the largest remaining difference from the device.

### 2. CPU speed

**Today:** the emulated Cortex-A53s are not paced to the H700 (4 x 1.5 GHz). Code can be
faster or slower than on hardware depending on the host.

**Options:** QEMU `-icount shift=N,sleep=on` to approximate a fixed instruction rate, or a
benchmark mode that reports guest CPU use against a device budget.

**Effort:** small to try, hard to calibrate. **Payoff:** medium.

### 3. muOS SDL2 behaviour

**Today:** stock SDL2 2.28.5 plus `sdl/muosfb.patch`. muOS's own SDL2 adds:

- four `SDL_Joystick*EventCodeById` functions (only the bundled DraStic uses them);
- the `SDL_HQ_SCALER`, `SDL_ROTATION` and `SDL_BLITTER_DISABLED` environment variables,
  exported by `script/var/display.sh` in MustardOS/internal and read from
  `device/sdl/{scaler,rotation,blitter_disabled}`.

Our build ignores the environment variables. The muOS SDL2 fork is not among the
MustardOS organisation's public repos, so this means reimplementing the behaviour in
`sdl/muosfb.patch` from the shipped library and the scripts that set the variables.

**Effort:** medium. **Payoff:** high for apps that rotate or scale.

## Missing or faked hardware

### 5. Wi-Fi

**Today:** wired QEMU user networking on `eth0`. muOS's network screens expect `wlan0`.

**Options:**

- `mac80211_hwsim` in the kernel, with `hostapd` on a second simulated radio inside the
  guest, so the real scan/join flow works and routes out through `eth0`.
- Simpler: rename the NIC to `wlan0` and stub the scan results, so connectivity checks and
  network screens behave as on the device.

**Effort:** medium. **Payoff:** medium (network apps such as Tailscale).

### 9. HDMI output

**Proposal:** a mode that resizes the framebuffer to 1280x720 and reports HDMI as connected,
to exercise muOS's HDMI and scaling paths.

**Effort:** medium. **Payoff:** low to medium.

### 10. Second SD card and USB storage

**Proposal:** optional second card image as `mmcblk1` (SD2) and a USB mass-storage image, for
apps that read ROMs or data from SD2 or USB.

**Effort:** small to medium. **Payoff:** medium.

## Developer workflow

### 14. Scripted UI tests

**Proposal:** build on `scripts/qmp.py`: press keys, wait until the screen matches a reference
image, assert, and run headless in CI. `scripts/snapshot.sh load` gives each test the same
starting state. App repos (e.g. the Tailscale plugin) could smoke-test
on the real OS instead of a bare container.

**Effort:** medium. **Payoff:** high.

### 15. Other H700 handhelds

**Proposal:** a `DEVICE=` setting that switches `board/name`, screen size and stick count for
the RG40XX, RG CubeXX, RG34XX and similar devices sharing this firmware family.

**Effort:** medium. **Payoff:** medium.

## Summary

| Item | Effort | Payoff |
| --- | --- | --- |
| 2 CPU pacing | Small to try | Medium |
| 10 SD2 and USB storage | Small to medium | Medium |
| 3 muOS SDL2 behaviour | Medium | High |
| 5 Wi-Fi | Medium | Medium |
| 14 Scripted UI tests | Medium | High |
| 1 GPU rendering | Large | Highest |

Suggested order: the small items first, then the muOS SDL2 behaviour, then GPU rendering if
the apps being tested need it.
