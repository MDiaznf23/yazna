-- config.lua — contoh shell lengkap. Simpan ke ~/.config/yazna/config.lua
-- Setiap kali file ini disimpan, Yazna memuat ulang sendiri.
local y = yazna

-- ── tema ────────────────────────────────────────────────────────────────
local c = {
  base = "#16181dee", card = "#23262e", line = "#ffffff14", text = "#e8e6e3",
  dim = "#8b90a0", accent = "#e0a458", ok = "#7fb685", warn = "#e76f51",
}
y.config { font = "Sans", size = 13, fg = c.text, fps = 60 }

-- ── potongan yang dipakai berulang ──────────────────────────────────────
local function pill(p)
  p.bg, p.radius, p.border = p.bg or c.base, 10, c.line
  p.padding, p.gap = p.padding or { 0, 12 }, p.gap or 8
  p.min_height = 32
  return y.row(p)
end

local function level(v) return v > 0.85 and c.warn or c.accent end

local function gauge(label, read)
  -- dibulatkan 2% supaya goyangan kecil tidak memicu gambar ulang
  local value = function() return math.floor(read() * 50 + 0.5) / 50 end
  return y.row { gap = 6,
    y.arc { width = 18, height = 18, thickness = 3, bg = "#ffffff1f", transition = 400,
      value = value, fg = function() return level(value()) end },
    y.text { text = label, size = 11, fg = c.dim },
  }
end

local function button(label, fn)
  return y.row { padding = { 8, 12 }, radius = 8, bg = c.card, transition = 120,
    hover = { bg = "#343945" }, justify = "center", on_click = fn, y.text { text = label } }
end

-- ── riwayat notifikasi (di bawah kalender) ───────────────────────────────
local nt = y.notifications

local function history()
  return y.column { gap = 8,
    y.row { gap = 10,
      y.text { text = "Notifikasi", weight = "bold", grow = 1 },
      y.text { text = "Bersihkan", size = 11, fg = c.dim, visible = function() return #nt.history > 0 end, on_click = function() nt:clear() end },
      y.text { text = "Jangan ganggu", size = 11, fg = c.dim },
      y.stack { width = 34, height = 18, radius = 9, transition = 150, bg = function() return nt.dnd and c.accent or "#4a4f5c" end,
        on_click = function() nt.dnd = not nt.dnd end,
        y.box { width = 14, height = 14, radius = 7, bg = "#ffffff", y = 2, transition = 150, x = function() return nt.dnd and 18 or 2 end } },
    },
    y.text { text = "Belum ada notifikasi", fg = c.dim, size = 12, visible = function() return #nt.history == 0 end },
    y.scroll { gap = 6, max_height = 190, visible = function() return #nt.history > 0 end, children = function()
      local r = {}
      for i, n in ipairs(nt.history) do
        r[i] = y.row { bg = c.card, radius = 9, padding = { 7, 10 }, gap = 8,
          y.column { grow = 1, gap = 1,
            y.text { text = n.summary, size = 12, weight = "bold" },
            n.body ~= "" and y.text { text = n.body:gsub("\n", " "), size = 11, fg = c.dim } },
          y.text { text = os.date("%H:%M", n.time), size = 11, fg = c.dim } }
      end
      return r
    end },
  }
end

-- ── popup kalender ──────────────────────────────────────────────────────
local view = y.state { shift = 0 }

local function month()
  local t = os.date("*t")
  local first = os.time { year = t.year, month = t.month + view.shift, day = 1, hour = 12 }
  local f = os.date("*t", first)
  local days = os.date("*t", os.time { year = f.year, month = f.month + 1, day = 0, hour = 12 }).day
  return f, days, view.shift == 0 and t.day or nil
end

local calendar = y.popup {
  on_close = function() view.shift = 0 end,
  build = function()
    local function arrow(s, d)
      return y.row { width = 26, height = 26, radius = 8, justify = "center", transition = 120, bg = "#00000000",
        hover = { bg = c.card }, on_click = function() view.shift = view.shift + d end, y.text { text = s, size = 15 } }
    end
    return y.column { bg = "#16181d", radius = 14, border = c.line, padding = 16, gap = 10, width = 310,
      y.row {
        y.text { text = function() return os.date("%B %Y", os.time(month())) end, size = 15, weight = "bold", grow = 1 },
        arrow("‹", -1), arrow("›", 1),
      },
      y.column { gap = 4, children = function()
        local f, days, today = month()
        local head, rows = { gap = 4, uniform = true }, {}
        for i, d in ipairs { "Sn", "Sl", "Rb", "Km", "Jm", "Sb", "Mg" } do
          head[i] = y.text { text = d, size = 11, fg = c.dim, grow = 1, justify = "center" }
        end
        rows[1] = y.row(head)
        local day = 1 - (f.wday + 5) % 7
        while day <= days do
          local r = { gap = 4, uniform = true }
          for i = 1, 7 do
            local on = day == today
            r[i] = y.row { grow = 1, height = 28, radius = 8, justify = "center", bg = on and c.accent or "#00000000",
              y.text { text = day >= 1 and day <= days and day or "", fg = on and "#16181d" or i > 5 and c.dim or c.text,
                weight = on and "bold" or "normal" } }
            day = day + 1
          end
          rows[#rows + 1] = y.row(r)
        end
        return rows
      end },
      y.box { height = 1, bg = c.line },
      history(),
    }
  end,
}

-- ── menu daya ───────────────────────────────────────────────────────────
-- Yang tidak bisa dibatalkan meminta konfirmasi lewat submenu.
local function sure(label, cmd)
  return { label, menu = { { "Ya, " .. label:lower(), function() y.exec(cmd) end } } }
end
local power = y.menu {
  { "Kunci", function() y.lock_now() end },
  { "Suspend", function() y.lock_now("systemctl suspend") end },
  "-",
  sure("Keluar sesi", "i3-msg exit || openbox --exit"),
  sure("Mulai ulang", "systemctl reboot"),
  sure("Matikan", "systemctl poweroff"),
}
y.on("power", function() y.menu({
  { "Kunci", function() y.lock_now() end }, { "Suspend", function() y.lock_now("systemctl suspend") end }, "-",
  sure("Keluar sesi", "i3-msg exit || openbox --exit"), sure("Mulai ulang", "systemctl reboot"), sure("Matikan", "systemctl poweroff"),
}, { anchor = "center" }):open() end)

-- ── popup sistem: volume, layar, media, prosesor, memori ───────────────
local function slider_row(label, value, on_change)
  return y.row { gap = 12,
    y.text { text = label, width = 52 },
    y.slider { grow = 1, value = value, on_change = on_change, bg = c.card, fg = c.accent },
    y.text { width = 38, justify = "end", fg = c.dim,
      text = function() return math.floor((value() or 0) * 100 + 0.5) .. "%" end },
  }
end

local function media_row()
  local m = y.media
  local function ctl(label, fn)
    return y.row { width = 30, height = 28, radius = 8, justify = "center", transition = 120, bg = "#00000000",
      hover = { bg = "#343945" }, on_click = fn, y.text { text = label } }
  end
  return y.row { bg = c.card, radius = 10, padding = 10, gap = 10, visible = function() return m.player ~= false end,
    y.image { width = 40, height = 40, radius = 6, src = function() return m.art or nil end,
      visible = function() return m.art ~= false end },
    y.column { grow = 1, gap = 2,
      y.text { text = function() return m.title end, weight = "bold" },
      y.text { text = function() return m.artist end, fg = c.dim, size = 11 },
    },
    ctl("«", m.previous),
    y.row { width = 52, height = 28, radius = 8, justify = "center", bg = c.accent, on_click = function() m.toggle() end,
      y.text { text = function() return m.playing and "Jeda" or "Putar" end, fg = "#16181d", size = 12, weight = "bold" } },
    ctl("»", m.next),
  }
end

local system = y.popup { build = function()
  local g
  local root = y.column { bg = "#16181d", radius = 14, border = c.line, padding = 16, gap = 14, width = 350,
    slider_row("Volume", function() return y.audio.volume end, function(v) y.audio:set(v) end),
    y.backlight.level and slider_row("Layar", function() return y.backlight.level end, function(v) y.backlight:set(v) end),
    media_row(),
    y.row { y.text { text = "Prosesor", grow = 1 },
      y.text { fg = c.dim, text = function() return string.format("%d%%", y.sys.cpu * 100) end } },
    y.graph { height = 44, fg = c.accent, bg = c.card, radius = 8, points = 40, ref = function(n) g = n end },
    y.row { y.text { text = "Memori", grow = 1 },
      y.text { fg = c.dim, text = function() return string.format("%.1f / %.1f GiB", y.sys.mem_used, y.sys.mem_total) end } },
    y.bar { height = 6, radius = 3, bg = c.card, fg = c.ok, transition = 400, value = function() return y.sys.mem end },
    y.row { gap = 8,
      y.row { grow = 1, gap = 4,
        y.svg("arrow-down", 14, { fg = c.dim }), y.text { text = function() return string.format("%.0f KB/s  ", y.sys.net_down / 1024) end, size = 11, fg = c.dim },
        y.svg("arrow-up", 14, { fg = c.dim }), y.text { text = function() return string.format("%.0f KB/s", y.sys.net_up / 1024) end, size = 11, fg = c.dim } },
      y.text { size = 11, fg = c.dim, text = function() return y.sys.temp and string.format("%.0f°C", y.sys.temp) or "" end } },
    y.row { gap = 8,
      button("Kunci", function() y.lock_now() end),
      y.row { grow = 1 },
      button("Daya", function(e) power:toggle(e.node) end),
    },
  }
  y.every(1, function() g:set("push", y.sys.cpu) end)
  return root
end }

-- ── launcher:  yazna msg launcher ───────────────────────────────────────
local ROWS = 8
local find = y.state { list = {}, sel = 1, top = 1 }

local function query(q) find.list, find.sel, find.top = y.search(q), 1, 1 end
local function move(d)
  local n = #find.list
  if n == 0 then return end
  find.sel = (find.sel - 1 + d) % n + 1
  if find.sel < find.top then find.top = find.sel
  elseif find.sel >= find.top + ROWS then find.top = find.sel - ROWS + 1 end
end

local launcher
local function start(i)
  local app = find.list[i]
  launcher:close()
  if app then y.launch(app) end
end
local MOVE = { Down = 1, Up = -1, Next = ROWS, Prior = -ROWS, Tab = 1, ISO_Left_Tab = -1 }

launcher = y.popup { anchor = "top", margin = { 150, 0, 0, 0 },
  on_key = function(e)
    local d = MOVE[e.key] or e.ctrl and ({ n = 1, p = -1, j = 1 })[e.key]
    if d then move(d); return true end
  end,
  build = function()
    query("")
    return y.column { width = 520, bg = "#16181d", radius = 14, border = c.line, padding = 10, gap = 6,
      on_scroll = function(e) move(-e.dir) end,
      y.input { placeholder = "Cari aplikasi", size = 17, padding = { 10, 10 },
        on_change = query, on_submit = function() start(find.sel) end },
      y.column { gap = 2, children = function()
        local r = {}
        for i = find.top, math.min(#find.list, find.top + ROWS - 1) do
          local app = find.list[i]
          r[#r + 1] = y.row { height = 40, radius = 9, padding = { 0, 10 }, gap = 12,
            bg = function() return find.sel == i and c.card or "#00000000" end,
            hover = { bg = c.card }, on_click = function() start(i) end,
            y.icon(y.icon_path(app.icon, 24) or "application-x-executable", 24),
            y.text { text = app.name },
            y.text { text = app.comment, fg = c.dim, size = 11, grow = 1 },
          }
        end
        if #r == 0 then r[1] = y.text { text = "Tidak ada yang cocok", fg = c.dim, padding = 12 } end
        return r
      end },
    }
  end,
}
y.on("launcher", function() launcher:toggle() end)

-- ── notifikasi ──────────────────────────────────────────────────────────
local function card(n)
  return y.row { width = 340, bg = "#16181d", radius = 12, padding = 12, gap = 12, align = "start",
    border = function() return n.urgency == 2 and c.warn or c.line end,
    on_click = function(e)
      if e.button == 1 and n.default then nt:invoke(n.id) else nt:dismiss(n.id) end
    end,
    y.image { width = 40, height = 40, radius = 8, visible = function() return n.pixels ~= false or n.icon ~= false end,
      src = function() return n.icon or nil end, pixels = function() return n.pixels end },
    y.column { grow = 1, gap = 3,
      y.text { text = function() return n.summary end, weight = "bold" },
      -- 264 = 340 dikurangi padding, gambar, dan jarak
      y.text { text = function() return n.body end, fg = c.dim, size = 12, wrap = true,
        width = function() return (n.pixels or n.icon) and 264 or 316 end,
        visible = function() return n.body ~= "" end },
      y.bar { height = 5, radius = 3, bg = c.card, fg = c.accent, value = function() return n.value or 0 end,
        visible = function() return n.value ~= false end },
      y.row { gap = 6, visible = function() return #n.actions > 0 end, children = function()
        local r = {}
        for i, a in ipairs(n.actions) do
          r[i] = y.row { padding = { 5, 10 }, radius = 7, bg = c.card, transition = 120, hover = { bg = "#343945" },
            on_click = function() nt:invoke(n.id, a.key) end, y.text { text = a.label, size = 12 } }
        end
        return r
      end },
    },
  }
end

y.overlay { anchor = "top-right", margin = { 52, 10, 0, 0 }, when = function() return #nt.popups > 0 end,
  build = function()
    return y.column { gap = 8, each = { key = "id", build = card, items = function()
      local r = {}
      for i = 1, math.min(5, #nt.popups) do r[i] = nt.popups[i] end
      return r
    end } }
  end }
y.on("dnd", function() nt.dnd = not nt.dnd; return nt.dnd and "jangan ganggu: nyala" or "jangan ganggu: mati" end)

-- ── bar, satu untuk tiap monitor ────────────────────────────────────────
for _, m in ipairs(y.monitors()) do
  y.panel { monitor = m.index, edge = "top", height = 34, margin = { 8, 10, 0, 10 }, dir = "stack",
    -- kiri: workspace
    y.row { place = "left", gap = 8,
      pill { padding = { 0, 10 }, gap = 6,
        on_scroll = function(e)
          local n = #y.wm.desktops
          y.goto_desktop((y.wm.current - 1 - e.dir) % n + 1)
        end,
        each = {
          key = "name",
          items = function() return y.wm.desktops end,
          build = function(d)
            return y.row { height = 20, min_width = 20, radius = 10, justify = "center", transition = 180,
              width = function() return d.current and 40 or 24 end,
              bg = function() return d.urgent and c.warn or d.current and c.accent or d.windows > 0 and "#3a3f4b" or "#ffffff10" end,
              on_click = function() y.goto_desktop(d.index) end,
              y.text { -- "3:web" -> 3, "desktop 1" -> 1
                text = function() return d.name:match("^%d+") or #d.name <= 3 and d.name or d.index end, size = 11, weight = "bold", transition = 180,
                fg = function() return d.current and "#16181d" or d.windows > 0 and c.text or c.dim end },
            }
          end,
        },
      },
      -- hanya di i3: mode binding yang sedang aktif, mis. "resize"
      pill { bg = c.warn, visible = function() return y.i3.mode ~= "default" end,
        y.text { text = function() return y.i3.mode end, size = 12, weight = "bold", fg = "#16181d" } },
      y.text { text = function() return y.wm.title end, max_width = 380, fg = c.text, padding = { 0, 4 },
        visible = function() return y.wm.title ~= "" end },
    },
    -- tengah: jam
    pill { place = "center", padding = { 0, 16 }, transition = 120, hover = { bg = "#2b2f39" },
      on_click = function(e) calendar:toggle(e.node) end,
      y.text { text = y.clock("%H:%M"), weight = "bold" },
      y.text { text = y.clock("%a, %d %b"), fg = c.dim, size = 12 },
    },
    -- kanan: tray + status
    y.row { place = "right", gap = 8,
      -- hanya satu tray per layar X, jadi dipasang di monitor pertama
      m.index == 1 and pill { gap = 0, visible = function() return y.wm.tray > 0 end, y.tray { size = 18, gap = 8 } },
    pill { gap = 12, transition = 120, hover = { bg = "#2b2f39" },
      on_click = function(e) system:toggle(e.node) end,
      gauge("CPU", function() return y.sys.cpu end),
      gauge("RAM", function() return y.sys.mem end),
      y.row { gap = 6, visible = function() return y.sys.battery ~= nil end,
        y.bar { width = 26, height = 10, radius = 3, bg = "#ffffff1f", transition = 400,
          value = function() return (y.sys.battery or 0) / 100 end,
          fg = function() return y.sys.charging and c.ok or (y.sys.battery or 100) < 20 and c.warn or c.text end },
        y.text { size = 11, fg = c.dim, text = function() return (y.sys.battery or 0) .. "%" end } },
    },
    },
  }
end

-- ── OSD:  yazna msg volume +5 | -5 | mute      yazna msg brightness +5 | -5 ──
local show = y.state { what = "Volume" }
local function level_now() return show.what == "Volume" and y.audio.volume or y.backlight.level or 0 end
local function muted() return show.what == "Volume" and y.audio.muted end
local osd = y.overlay { open = false, anchor = "bottom", margin = 60, build = function()
  return y.row { bg = "#16181d", radius = 14, border = c.line, padding = { 14, 18 }, gap = 14,
    y.text { text = function() return muted() and "Bisu" or show.what end, width = 56 },
    y.bar { width = 180, height = 8, radius = 4, bg = c.card, transition = 120, value = level_now,
      fg = function() return muted() and c.dim or c.accent end },
    y.text { text = function() return math.floor(level_now() * 100 + 0.5) .. "%" end, width = 40, justify = "end", fg = c.dim },
  }
end }

local function adjust(what, target)
  return function(arg)
    local d = tonumber((arg or ""):match("^([+-]%d+)%%?$"))
    if arg == "mute" and what == "Volume" then y.audio:toggle_mute()
    elseif d then target():change(d / 100)
    else return "error: pakai +5 atau -5" end
    show.what = what
    osd:flash(1.5)
  end
end
y.on("volume", adjust("Volume", function() return y.audio end))
y.on("brightness", adjust("Layar", function() return y.backlight end))
