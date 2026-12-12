# seagrass

A minimal, low-resource work-breaks + late-night-reminder app that lives in the
system tray. Written in C++ with [Dear ImGui](https://github.com/ocornut/imgui)
(stock look) and a [zserge/tray](https://github.com/zserge/tray) icon.

## Features
- **Work breaks** — work → short break → … → long break, configurable (minutes
  and seconds).
- **Late-night warnings** — after a configurable hour, nudges you to consider
  stopping, every N minutes.
- **System tray icon** (GTK/appindicator on Linux).
- **GUI settings panel** — every toggle and value below is adjustable there.
- **Break delivery**: desktop notification *or* a fullscreen overlay window.
- **Custom message pools** — separate pools for work vs late-night, each a list
  separated by three newlines (`\n\n\n`); a random entry is shown each time.
- **Fullscreen overlay** is customizable (background color + messages).
- **Pause breaks** for a configurable length (hours / minutes / seconds).
- **Idle render policy** — sleeps instead of rendering when nothing changes
  (battery friendly).

## Screenshots

Settings panel — every toggle, interval, message pool and the overlay colors are
editable here, and the day's session counters sit at the top:

![Seagrass settings panel](docs/settings.png)

Fullscreen break overlay — the message sits at 40% height with a live countdown,
`OK, done`, and `Snooze` (Space dismisses, Z snoozes):

![Seagrass fullscreen break overlay](docs/break-overlay.png)

## Build
Dependencies are provided by the nix devShell:

```sh
nix develop        # enter the dev shell
make               # build -> ./seagrass
make run           # build + run
```

Without nix, install `gcc`, `pkg-config`, `glfw3`, `glew`, `gtk3`,
`libappindicator-gtk3` and run `make`.

## Layout
The source is split into small modules, all coordinated through `src/app.h` and
the shared `App g` state (`src/state.cpp`). ImGui/GLFW/GTK live on different
threads and communicate only through the atomics in `App`.

- `src/main.cpp` — entry point: config, single-instance lock, thread spawn
- `src/app.h` — shared internal interface (cross-module declarations)
- `src/seagrass.h` — `Settings` + `App` shared-state types
- `src/state.cpp` — the process-wide `App g` + small pure helpers
- `src/config.cpp` — XDG config persistence (`~/.config/seagrass/config`)
- `src/notify.cpp` — libnotify queue (emitted on the main GTK thread)
- `src/timer.cpp` — the pomodoro / late-night timer engine
- `src/ui.cpp` — ImGui settings panel + fullscreen break overlay
- `src/tray.cpp` — tray icon/menu + main-thread GTK loop (incl. freeze watchdog)
- `src/window.cpp` — the GLFW/ImGui window loop (worker thread)
- `third_party/imgui/` — vendored Dear ImGui (pinned)
- `third_party/tray/` — vendored zserge/tray (pinned)
- `icon.svg` — tray icon source: three tapered blades drawn in `currentColor`
- `icon.png` — 256 px raster of the same, and what the tray actually loads
  (the app looks for `icon.png` then `icon.svg` next to the executable; a plain
  nix shell's gdk-pixbuf has no SVG loader, so the PNG is the one that renders)
- `Makefile`, `flake.nix`

## How this was built
Design decisions here; implementation written with an AI coding agent. The shape
is the interesting part: one process, three threads joined only by atomics, an
ImGui panel instead of a toolkit, and a render loop that sleeps when nothing
changes so it can sit in the tray all day without showing up in `top`. Using an
agent to type it faster does not change who owns those decisions — the two-order
footprint gap against the Electron break apps is the point.

## Roadmap (later)
- Cross-platform tray/notification backends (macOS / Windows)

## License

MIT — see [LICENSE](LICENSE). The vendored `third_party/imgui` and
`third_party/tray` keep their own MIT licenses.
