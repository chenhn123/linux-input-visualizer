# Linux Input Visualizer

Touch, mouse and pen event demo for Linux (GTK 3 + Cairo, X11 and Wayland).
Port of Win32InputVisualizer.

## Build and run

    sudo apt install build-essential pkg-config libgtk-3-dev   # Debian/Ubuntu
    sudo dnf install gcc-c++ make pkgconf-pkg-config gtk3-devel # Fedora
    make
    ./input-visualizer [--fullscreen] [--no-hud] [--version]

The version (`APP_VERSION` at the top of `main.cpp`) is shown in the
window title and the HUD header.

## Cross compiling

    make ARCH=arm64          # also armhf, riscv64, amd64
    make cross-all           # arm64 and armhf
    make ARCH=arm64 SYSROOT=/path/to/arm64-rootfs

The output is `input-visualizer-<arch>`. Debian/Ubuntu setup for arm64:

    sudo apt install g++-aarch64-linux-gnu
    sudo dpkg --add-architecture arm64
    # Ubuntu only: restrict existing sources to amd64 and add ports.ubuntu.com
    # sources for arm64 (see below), then:
    sudo apt update && sudo apt install libgtk-3-dev:arm64

If multiarch gives dependency conflicts, build a rootfs instead and use SYSROOT:

    sudo debootstrap --arch arm64 --include=libgtk-3-dev,libc6-dev,g++ \
        bookworm /opt/arm64-root http://deb.debian.org/debian

## Keys

F11 / Alt+Enter full screen, Shift+F11 all monitors (X11), Esc exit,
H / Tab HUD, P sample points, G grid, T labels, Ctrl+Z undo, C / Delete clear.

## Differences from the Windows version

- No touch contact size or orientation: GTK 3 does not expose them.
- No edge-gesture switch: disable gestures in your desktop environment.
- Pen tilt degrees are approximate (GDK reports -1..1).
- Every sample is a solid dot (motion compression is off; there is no history list).

## Debugging a driver

The app shows events after the kernel, libinput and the display server.
Compare with the lower layers when something looks wrong:

    sudo evtest                          # raw evdev, including ABS_MT_TOUCH_MAJOR
    sudo libinput debug-events --verbose # what libinput makes of it

A touchscreen needs INPUT_PROP_DIRECT, or it may be treated as a touchpad.
