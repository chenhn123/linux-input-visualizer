# Linux Input Visualizer

Touch, mouse and pen event demo for Linux, ported from
[Win32InputVisualizer](https://github.com/chenhn123/Win32InputVisualizer).

Each graphics/input backend lives in its own folder:

| Folder | Backend | Status |
|---|---|---|
| `gtk3/` | GTK 3 + Cairo (X11 and Wayland) | working, see `gtk3/README.md` |

Build a backend with `make` inside its folder.
