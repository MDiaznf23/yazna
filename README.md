<div align="right"><b>English</b> · <a href="README.id.md">Bahasa Indonesia</a></div>

# Yazna

A desktop UI framework for X11 (i3, openbox, and other EWMH window managers). The core is written in C, the interface is written in Lua.

![A desktop built with Yazna](docs/images/desktop.webp)

<div align="center"><sub>The bar, control center and every other panel here are drawn by Yazna. Config: <a href="https://github.com/MDiaznf23/openbox-dynamic">openbox-dynamic</a></sub></div>

## How it looks in code

This is a complete `config.lua`:

```lua
local y = yazna
y.panel { edge = "top", height = 28, bg = "#1b1d23", padding = { 0, 12 }, gap = 12,
  y.text { text = function() return y.wm.title end, grow = 1 },
  y.text { text = y.clock("%H:%M") },
}
```

And this is the result, with the window title on the left and a clock on the right:

![The bar from the code above](docs/images/first-bar.png)

Set a property to a **function** and it updates by itself whenever the state it reads changes.

Want to build your own widgets? Start with the [widget guide](docs/guide.md).

## Install

**Arch Linux (AUR)**

```sh
yay -S yazna
mkdir -p ~/.config/yazna && cp /usr/share/yazna/{config,lock,dock}.lua ~/.config/yazna/
yazna
```

**From source**

```sh
# Debian / Ubuntu / Mint
sudo apt install build-essential pkg-config libluajit-5.1-dev libpango1.0-dev libcairo2-dev \
  libxcb1-dev libxcb-randr0-dev libxcb-shape0-dev libxcb-xfixes0-dev libxcb-composite0-dev \
  libxcb-damage0-dev libxcb-xkb-dev libxcb-xtest0-dev libxkbcommon-x11-dev libdbus-1-dev libjpeg-dev \
  libxcb-screensaver0-dev libpam0g-dev
sudo apt install librsvg2-2 papirus-icon-theme pulseaudio-utils     # optional: SVG icons, volume
# Arch
sudo pacman -S --needed base-devel luajit pango cairo libxcb libxkbcommon-x11 dbus libjpeg-turbo pam
sudo pacman -S --needed librsvg papirus-icon-theme libpulse     # optional: SVG icons, volume

make
sudo make install
mkdir -p ~/.config/yazna && cp examples/{config,lock,dock}.lua ~/.config/yazna/
yazna
```

Save `config.lua` and Yazna reloads by itself. If the config has an error, the previous UI keeps running and the error is printed to stderr.

### i3

In `~/.config/i3/config`, remove the `bar { }` block, then add:

```
exec --no-startup-id yazna
bindsym $mod+d exec --no-startup-id yazna msg launcher
bindsym $mod+Escape exec --no-startup-id yazna lock
bindsym $mod+Shift+p exec --no-startup-id yazna msg power
bindsym XF86AudioRaiseVolume exec --no-startup-id yazna msg volume +5
bindsym XF86AudioLowerVolume exec --no-startup-id yazna msg volume -5
bindsym XF86AudioMute        exec --no-startup-id yazna msg volume mute
bindsym XF86MonBrightnessUp   exec --no-startup-id yazna msg brightness +5
bindsym XF86MonBrightnessDown exec --no-startup-id yazna msg brightness -5
```

The `bar { }` block has to go because only one program can own the system tray. The same applies to notifications, so stop `dunst` if you use it. If another program still owns either one, Yazna tells you on stderr.

### openbox

Add `yazna &` to `~/.config/openbox/autostart`, and in `rc.xml`:

```xml
<keybind key="W-d"><action name="Execute"><command>yazna msg launcher</command></action></keybind>
<keybind key="XF86AudioRaiseVolume"><action name="Execute"><command>yazna msg volume +5</command></action></keybind>
```

## Examples

| File | What it is |
|---|---|
| `examples/config.lua` | A complete shell: bar, launcher, notifications, media, power menu |
| `examples/galeri.lua` | Every basic widget in one window |
| `examples/dock.lua` | A dock with a window list, load it with `require "dock"` |
| `examples/lock.lua` | Lock screen |
| `examples/minimal.lua` | A three-line bar |

`yazna -c examples/galeri.lua`:

![Widget gallery](docs/images/widgets.png)

## Lock screen

`yazna lock` locks the session with your login password through PAM. `yazna -c lock.lua` shows a preview without locking.

- The command returns only after the screen is locked, so `yazna lock && systemctl suspend` is safe.
- To lock after 10 idle minutes, add this to your config: `y.on_idle(600, function() y.lock_now() end)`.
- If `lock.lua` fails or hangs, a plain screen replaces it and the session stays locked.
- If the locker process dies, a watchdog restarts it. During that gap (under a second) the screen is open. This is a limit of X11.
- **The first time you try it, keep another TTY ready** (`Ctrl+Alt+F2`, then log in). If your password is not accepted, run `pkill -9 -f "yazna lock"`, once for all of its processes.
- Arch uses `pam_faillock`: three wrong attempts lock your account for 10 minutes, same as on the login screen.

## Command line

`yazna [-c file]` · `yazna lock [-c file]` · `yazna msg <name> [arg...]` · `yazna --version`

Built-in messages: `reload`, `quit`, `stats`.

## API

### Widgets

| Function | Description |
|---|---|
| `row`, `column`, `stack` | Containers: horizontal, vertical, layered |
| `text { text = "..." }` | Text. Ends with `…` when space runs out, use `wrap = true` + `width` for multiple lines |
| `image { src = "x.png", width = 24 }` | PNG, JPEG or SVG, scaled down to the displayed size |
| `icon("firefox", 24)` | Icon from the icon theme (`y.config { icon_theme = "Papirus-Dark" }` forces a theme) |
| `slider { value = fn, on_change = fn }` | Drag or scroll. Inside a `scroll`, the wheel moves the page instead. `on_done(v)` runs on release |
| `input { placeholder = "...", on_change = fn, on_submit = fn }` | Text field, only inside a popup. `password = true` hides the text |
| `tray { size = 18, gap = 8 }` | System tray, use only one. Icon count: `y.wm.tray` |
| `bar`, `arc` | Progress. `value` is 0..1, `fg` is the fill, `bg` is the track, `thickness` for arc |
| `graph { points = 60 }` | Graph. `node:set("push", 0.4)` adds a point |
| `canvas { draw = fn }` | Custom drawing, see the [guide](docs/guide.md#4-custom-drawing) |
| `scroll { max_height = 300 }`, `grid { columns = 3 }` | Scrollable content, equal-width columns |
| `spacer()` / `spacer(px)` | Empty space |

Common properties: `width height min_width min_height max_width max_height grow padding gap align justify visible opacity bg bg2 gradient fg border border_width radius font size weight`.

- `padding`: a number, `{vertical, horizontal}`, or `{top, right, bottom, left}`.
- `align`/`justify`: `start center end stretch`, plus `between` for justify.
- `place` for children of `stack`: `fill center left right top bottom top-left top-right bottom-left bottom-right`.
- `bg2` + `gradient = "vertical"` makes a gradient.
- `x`, `y`: free position inside a `stack`. `rotate` (degrees), `scale`, `shift_x`, `shift_y`: transforms that do not affect layout. Clicks follow the transformed shape.
- `shadow = 12` or `{ blur, x, y, color }`. `clip = true` clips the content to `radius`.
- `tooltip = "..."`, `cursor = "hand|text|move|cross|resize-h|resize-v|wait"`.
- Text: `markup = true` enables `<b>` and `<span foreground=...>` (wrap untrusted text in `y.escape`). Images: `fit = "cover"`, and `tint = true` colors an icon with `fg`.
- `transition = 180` (ms) animates changes to `width height opacity value x y rotate scale shift_x shift_y` and all colors. `easing = "out|linear|in|in-out|back|spring"`.
- `hover = { bg = "#333" }` applies while the pointer is over the widget.
- `on_click on_scroll on_enter on_leave on_motion on_drag on_release` receive `e` with `node button dir x y w h`.
- `ref = function(node) ... end` gives you the node, and `node:set("bg", "#fff")` changes it directly.

### Dynamic children

```lua
y.row { children = function() return { ... } end }          -- rebuilt on every change
y.row { each = { key = "id", items = fn, build = fn } }     -- existing nodes are kept
```

Use `each` for lists that need animation. The argument passed to `build` is reactive state, so read its fields inside a function.

### State

```lua
local s = y.state { n = 0 }
y.text { text = function() return "n = " .. s.n end }
s.n = s.n + 1
y.effect(function() print(s.n) end)
```

`y.persist("name", { ... })` works the same way, but survives reloads and restarts (`{ disk = false }`: reloads only).

Only top-level fields are tracked. For tables, replace the whole table (`s.list = new`) instead of changing its contents.

### Windows

```lua
y.panel { edge = "top", monitor = 1, height = 30, margin = { 8, 10, 0, 10 }, reserve = true, ... }
local p = y.popup { build = function() return y.column { ... } end }    -- p:toggle(e.node)
local o = y.overlay { anchor = "bottom", margin = 60, open = false, build = ... }  -- o:flash(1.5)
y.overlay { anchor = "top-right", layer = "below", click_through = true, build = ... }   -- desktop widget
y.window { title = "...", width = 400, height = 300, build = ... }      -- regular window
local m = y.menu { { "Label", fn }, "-", { "More", menu = { ... } } }   -- m:open(e.node)
```

A `popup` holds the keyboard while it is open: `Escape` closes it, `Tab` moves between text fields, and `on_key = function(e) ... end` receives `e.key e.text e.ctrl e.shift e.alt e.super` (return `true` if you handled the key). While `popup:capture(true)` is on, every key goes to `on_key`, even `Super` and the shortcuts of your window manager, which is what you need to record a shortcut. A popup opened from another popup becomes a submenu. `side = "right"` sets which side it opens on. With `anchor = "center"` it floats on the screen instead of attaching to a widget. `overlay { when = fn }` is shown while `fn` returns true.

Popup and overlay content is built when it opens, and its memory is freed when it closes.

### Time, processes, system

```lua
y.clock("%H:%M")                 -- reactive function
y.every(5, fn)  y.after(1, fn)   -- return a cancel function
y.exec("firefox")                -- detached from yazna
y.spawn("cmd", function(out, code) end)
y.listen("pactl subscribe", function(line) end)
y.run(function() local out = y.spawn("cmd"); y.sleep(1) end)
y.read("/sys/class/...")         -- read a file without a new process

y.sys.cpu mem mem_used mem_total battery charging temp net_down net_up
y.wm.desktops current title class     y.goto_desktop(i)
y.wm.windows   -- { id title class desktop focused urgent minimized }
y.wm.focus(id) close(id) minimize(id) move(id, desktop)
y.bind("Super+space", fn)            -- global hotkey
y.on_idle(300, on_idle, on_resume)
y.on("name", function(arg) return "reply" end)     -- yazna msg name arg
y.monitors()
y.config { font = "Inter", size = 13, fg = "#eee", fps = 60, memory_limit = 64 }
```

### Services

Each service starts only when your config first uses it.

```lua
y.search("fire")  y.apps()  y.launch(app)                    -- .desktop applications
y.svg("wifi-4", 20, { fg = "#fff" })                      -- SVG icon from the icons/ folder, colored with fg
y.window_icon(w.class)  y.window_app(w.class)             -- icon name, and the matching application
y.window_preview(w.id, 220, 130)                         -- live window preview (needs a compositor)
y.hover_card { delay, build }  :enter(node, data) :leave() -- card shown on hover
y.files(folder)                                          -- file names in a folder
y.audio.volume  .muted      y.audio:set(0.5) :change(0.05) :toggle_mute()
y.backlight.level           y.backlight:set(0.8) :change(-0.05)   -- nil if there is none
y.media.player .title .artist .album .art .playing      y.media.toggle() .next() .previous()
y.media.length .players  y.media.select(name)  y.media.position(function(seconds) end)
y.media.seekable  y.media.seek(seconds)

local n = y.notifications   -- n.popups, n.history, n.dnd
n.timeout = { [0] = 4, [1] = 8, [2] = 0 }              -- seconds per urgency, 0 = stays
n:dismiss(id)  n:invoke(id, "action-key")  n:clear()
n:hold(id, true)      -- pause its timer, for example while the pointer is over it; false resumes
-- each notification: id app summary body urgency icon pixels actions default value time

y.i3.mode .workspaces .connected      y.i3.cmd("...")  y.i3.on("window", fn)
y.lock_now()  y.lock_now("systemctl suspend")

y.process { cmd, on_line, on_exit }   y.socket(path, fn)   y.watch(path, fn)
y.json.encode(v)  y.json.decode(s)    y.animate { from, to, duration, easing, loop, on }
y.mix(a, b, 0.5)  y.alpha(c, 0.5)     y.palette("image.jpg", 6)   -- dominant colors

y.bus.call { bus = "system", dest = ..., path = ..., iface = ..., member = ..., sig = "s", args = { "x" },
  reply = function(ok, ...) end }
y.bus.on { iface = ..., member = ..., fn = function(...) end }
```

Avoid `y.every(1, function() y.spawn("date") end)`, it starts a new process every second. Use `y.clock`, `y.sys` or `y.read` instead.

## Limitations

- Not supported yet: GPU shaders, blur behind panels (use picom), and dropping files onto a widget (Yazna only detects that a file is being dragged over it).
- i3 always reserves space for top and bottom docks, even with `reserve = 0`.
- i3 has no side docks. `left`/`right` panels still show, but you have to reserve the space yourself with `gaps left 40`.
- The tray uses the XEmbed protocol, same as i3bar. Apps that only support StatusNotifier do not show up.
- Text fields do not support selection, IME or dead keys yet.
- Audio goes through `pactl` (PulseAudio, or PipeWire with `pipewire-pulse`).
- Without a compositor, transparent panels show the wallpaper (set it with `feh`, `nitrogen`, etc.) instead of the windows behind them.

## Development

- `make debug` builds `yazna-debug` with ASan/UBSan. Use it only for finding bugs, it needs far more RAM.
- `make test` runs the tests in Xvfb (needs `xvfb openbox xdotool x11-utils x11-xserver-utils`, optionally `dbus xclip`).
- `YAZNA_DEBUG=1` prints X errors.
- The module overview is at the top of `src/yazna.h`.

## Support this project

Yazna is free and open source. If it helps you build your desktop, you can buy the developer a coffee ☕

[![PayPal](https://img.shields.io/badge/PayPal-mdiaznf23-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/paypalme/mdiaznf23)
[![Trakteer](https://img.shields.io/badge/Trakteer-mdiaznf23-BE1E2D?style=for-the-badge)](https://trakteer.id/mdiaznf23)

- **PayPal** — for supporters outside Indonesia.
- **Trakteer** — for supporters in Indonesia (QRIS, e-wallets, bank transfer).

Other kinds of support mean a lot too: star ⭐ this repo, report bugs in [Issues](https://github.com/MDiaznf23/yazna/issues), or send a pull request.

## License

MIT, see [LICENSE](LICENSE). The icons in `examples/icons` are licensed under Apache 2.0.
