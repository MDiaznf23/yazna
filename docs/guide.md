<div align="right"><b>English</b> · <a href="panduan.md">Bahasa Indonesia</a></div>

# Building your own widgets

Everything in Yazna is made of four things: **nodes** (boxes, text, canvases, ...), **state**, **windows** and **data sources**. A bar, a dock, a launcher or a lock screen is just a combination of them.

The fastest way to learn: run `yazna -c examples/galeri.lua`, edit the file, save it, and see what changes.

![Widget gallery](images/widgets.png)

## 1. A component is just a function

```lua
-- ~/.config/yazna/widget/button.lua
local y = yazna
return function(label, action)
  return y.row { padding = { 7, 14 }, radius = 8, bg = "#2a2e38", transition = 120,
    hover = { bg = "#3a3f4c" }, on_click = action, y.text { text = label } }
end
```

```lua
-- config.lua
local y = yazna
local button = require "widget.button"
y.panel { height = 32, button("Terminal", function() y.exec("alacritty") end) }
```

Files in subfolders also trigger the automatic reload.

## 2. Pick a window type

| To build | Use |
|---|---|
| A bar or dock | `y.panel` |
| A menu, launcher, or panel that closes when you click outside | `y.popup` |
| An OSD, notification, or desktop widget | `y.overlay` (`layer = "below"`, `click_through = true`) |
| A small app managed by the window manager | `y.window` |
| A lock screen | `y.lock_screen` in `lock.lua` |

## 3. Layout

- `row` and `column` cover almost everything. `grow = 1` fills the remaining space.
- `stack` puts children on top of each other. Position them with `place` (`fill`, `center`, `top-left`, ...) or freely with `x` and `y`.
- `grid { columns = 3 }` makes equal-width columns.
- `scroll { max_height = 300 }` is for long content.

## 4. Custom drawing

```lua
y.canvas { width = 120, height = 120, draw = function(c, w, h)
  c:color("#e0a458"):line_width(6):cap("round")
   :arc(w / 2, h / 2, 50, -90, -90 + 360 * y.sys.cpu):stroke()
  c:text(w / 2, h / 2 - 10, ("%d%%"):format(y.sys.cpu * 100), { align = "center", size = 16 })
end }
```

State you read inside `draw` is tracked, so this canvas redraws only when the CPU usage changes.

Canvas methods: `move_to line_to curve_to rect rrect arc circle close new_path` · `fill stroke clip paint` · `color linear radial` · `line_width cap join dash operator` · `translate rotate scale save restore` · `text image`. Angles are in degrees.

## 5. Animation

- `transition = 200` + `easing = "out|in|in-out|linear|back|spring"` animates property changes, including `rotate scale shift_x shift_y x y`.
- `y.animate { from, to, duration, easing, loop, on = function(v) end }` is for everything else, such as a canvas.

A `loop` animation keeps using the CPU. On an older laptop, use it only in popups that stay open briefly.

## 6. Connect any data source

| Source | Use |
|---|---|
| A command that runs once | `y.spawn("cmd", fn)` |
| A program that keeps printing output | `y.listen("cmd", fn)` |
| A program you also send input to | `y.process { cmd, on_line, on_exit }`, then `:send(text)` |
| A socket (mpd, bspwm, ...) | `y.socket(path, fn)` |
| A file that changes | `y.watch(path, fn)` + `y.read(path)` |
| D-Bus | `y.bus.call`, `y.bus.on`, `y.bus.own` |
| i3 | `y.i3.cmd`, `y.i3.on("window", fn)` |
| The internet | `y.spawn("curl -s ...", function(out) y.json.decode(out) end)` |

Store the result in `y.state`, and every widget that reads it updates by itself.

## 7. SVG icons

```lua
local s = y.state { on = true }
y.svg("wifi-4", 20, { fg = "#ffcc00" })                         -- ~/.config/yazna/icons/wifi-4.svg, colored with fg
y.svg(function() return s.on and "volume-high" or "volume-off" end, 20)
y.svg("logo", 24, { tint = false })                             -- keep the original colors
```

Put any `.svg` file in `icons/` and use its name without the extension. To replace a built-in icon, add a file with the same name.

`y.icon("firefox", 24)` is different: it loads an application icon from your icon theme (Tela, Papirus).

## 8. A Python backend

Windows, workspaces, notifications, media, volume, battery and the tray are built in and need no script. For anything else, print one JSON object per line, like `deflisten` in Eww.

```python
# ~/.config/yazna/scripts/temp.py
import json, time
while True:
    temp = int(open("/sys/class/thermal/thermal_zone0/temp").read()) // 1000
    print(json.dumps({"temp": temp}), flush=True)      # flush is required
    time.sleep(5)
```

```lua
local s = y.state { temp = 0 }
y.listen("python3 " .. CONFIG_DIR .. "/scripts/temp.py", function(line)
  local d = y.json.decode(line)
  if d then s.temp = d.temp end
end)
y.text { text = function() return s.temp .. "°C" end }          -- updates by itself
```

- To send input too: `local p = y.process { cmd = "python3 ...", on_line = fn }`, then `p:send("hello\n")`. You add the newline yourself.
- The script stops when Yazna exits or reloads.
- Each Python process takes about 10 MB, so small things are cheaper to write in Lua.

## 9. Hover cards and window previews

```lua
local preview = y.window_preview        -- get it early in the config, so minimized windows still have an image
local card = y.hover_card { delay = 400, side = "top", build = function(w)
  return y.column { bg = "#16181d", radius = 10, padding = 8, gap = 6, y.text { text = w.title }, preview(w.id, 220, 130) }
end }
-- on any widget:
--   on_enter = function(e) card:enter(e.node, w) end, on_leave = function() card:leave() end
```

Previews need a compositor (fastcompmgr, picom). Without one, `y.window_has_preview(w.id)` returns false, so show the app icon instead.

For a complete example, see [`taskbar.lua`](https://github.com/MDiaznf23/openbox-dynamic/blob/main/.config/yazna/taskbar.lua) in openbox-dynamic: one icon per app, with live previews.

### Files dragged from other apps

`on_drag_over = function(e) end` and `on_drag_away = function(e) end` run when a file from another app is dragged over a widget. Normal hover events do not arrive during a drag.

Yazna does not receive the file itself. This is useful for things like bringing the target window to the front, which is what `taskbar.lua` does.

## 10. Complete example: quick notes

Press `Super+n`, type a note, press Enter. Click a note to delete it.

```lua
local y = yazna
local saved = y.persist("notes", { list = {} })          -- survives reloads and restarts

local popup = y.popup { anchor = "center", build = function()
  local field
  local function add(text)
    if text == "" then return end
    local new = { text }
    for _, x in ipairs(saved.list) do new[#new + 1] = x end
    saved.list = new                                     -- replace the table, do not change its contents
    field:set_text("")
  end
  field = y.input { placeholder = "Type a note, then press Enter", on_submit = add }
  return y.column { width = 340, bg = "#16181d", radius = 14, padding = 14, gap = 10, field,
    y.scroll { max_height = 260, gap = 4, children = function()
      local rows = {}
      for i, text in ipairs(saved.list) do
        rows[i] = y.row { padding = 8, radius = 8, bg = "#23262e", hover = { bg = "#4a2b2b" }, tooltip = "Click to delete",
          on_click = function()
            local rest = {}
            for j, x in ipairs(saved.list) do if j ~= i then rest[#rest + 1] = x end end
            saved.list = rest
          end, y.text { text = text } }
      end
      return rows
    end } }
end }

y.bind("Super+n", function() popup:toggle() end)         -- global hotkey, no WM config needed
```

![The quick notes popup](images/notes.png)

## 11. Troubleshooting

- Errors are printed in the terminal where Yazna runs, with the line number.
- `yazna msg stats` shows Lua memory, the number of nodes, and wakeups. If `wakeups` climbs quickly while nothing is happening, a timer or animation is running too often.
- A callback that runs longer than 3 seconds is stopped, so a popup can never freeze your keyboard.
