-- galeri.lua — semua alat dasar dalam satu window. Buka: yazna -c examples/galeri.lua
-- Tiap kartu berdiri sendiri: salin yang kamu perlukan ke config-mu.
local y = yazna
y.config { size = 13, fg = "#e8e6e3" }
local C = { bg = "#14161b", card = "#1d2027", hi = "#2a2e38", dim = "#8b90a0", a = "#e0a458", b = "#6fa8dc", c = "#7fb685", d = "#d16d6a" }

local function card(title, body)
  return y.column { bg = C.card, radius = 14, padding = 14, gap = 10, height = 190,
    y.text { text = title, size = 12, fg = C.dim }, y.stack { grow = 1, body } }
end

-- 1. Kanvas: jam analog
local function clock()
  local now = y.clock("%H:%M:%S")
  return y.canvas { width = 130, height = 130, place = "center", draw = function(c, w, h)
    local hh, mm, ss = now():match("(%d+):(%d+):(%d+)")
    local r = w / 2 - 4
    c:translate(w / 2, h / 2)
    c:radial(0, 0, r, "#2b303b", "#1f232b"):circle(0, 0, r):fill()
    for i = 0, 11 do
      c:save():rotate(i * 30):color(i % 3 == 0 and "#e8e6e3" or "#5b6070")
      c:rrect(-1, -r + 5, 2, i % 3 == 0 and 9 or 5, 1):fill():restore()
    end
    local function hand(deg, len, width, col)
      c:save():rotate(deg):color(col):line_width(width):cap("round"):move_to(0, 8):line_to(0, -len):stroke():restore()
    end
    hand((hh % 12 + mm / 60) * 30, r * 0.5, 5, "#e8e6e3")
    hand(mm * 6, r * 0.74, 3.5, "#e8e6e3")
    hand(ss * 6, r * 0.82, 1.5, C.a)
    c:color(C.a):circle(0, 0, 4):fill()
  end }
end

-- 2. Transformasi: arahkan mouse ke kotaknya
local function transforms()
  local function tile(col, p)
    p.width, p.height, p.radius, p.bg, p.transition, p.shadow = 54, 54, 12, col, 350, 10
    p.on_click = function() end
    return y.box(p)
  end
  return y.row { place = "center", gap = 26,
    tile(C.a, { rotate = 0, hover = { rotate = 90 }, easing = "spring", tooltip = "rotate + spring" }),
    tile(C.b, { scale = 1, hover = { scale = 1.25 }, easing = "back", tooltip = "scale + back" }),
    tile(C.c, { shift_y = 0, hover = { shift_y = -12 }, easing = "in-out", tooltip = "shift_y" }),
  }
end

-- 3. Scroll
local function list()
  local rows = { gap = 4 , max_height = 130 }
  for i = 1, 30 do
    rows[i] = y.row { height = 26, radius = 7, padding = { 0, 10 }, bg = C.hi, y.text { text = "Baris " .. i, grow = 1 },
      y.text { text = i % 3 == 0 and "•" or "", fg = C.a } }
  end
  return y.scroll(rows)
end

-- 4. Posisi bebas + geser: seret bulatannya
local function drag()
  local pos = y.state { x = 40, y = 40 }
  return y.stack { bg = C.hi, radius = 10, clip = true,
    y.canvas { draw = function(c, w, h)
      c:color("#ffffff10"):line_width(1)
      for i = 20, w, 20 do c:move_to(i + 0.5, 0):line_to(i + 0.5, h) end
      for i = 20, h, 20 do c:move_to(0, i + 0.5):line_to(w, i + 0.5) end
      c:stroke():color(C.b):line_width(2):dash(5, 4):move_to(0, h):curve_to(pos.x, h, pos.x, pos.y, pos.x + 16, pos.y + 16):stroke()
    end },
    y.box { width = 32, height = 32, radius = 16, bg = C.b, cursor = "move", shadow = 8,
      x = function() return pos.x end, y = function() return pos.y end,
      on_drag = function(e) pos.x, pos.y = pos.x + e.x - 16, pos.y + e.y - 16 end },
  }
end

-- 5. Menu, markup, input
local menu = y.menu {
  { "Buka terminal", function() y.exec("xterm") end }, "-",
  { "Warna", menu = { { "Merah" }, { "Hijau" }, { "Lagi", menu = { { "Ungu" }, { "Jingga" } } } } },
  { "Tidak aktif", disabled = true },
}
local function controls()
  local v = y.state { x = 0.6, on = true }
  return y.column { gap = 12, justify = "center",
    y.text { markup = true, text = "<b>Markup</b> <i>miring</i> <span foreground='#e0a458'>berwarna</span>" },
    y.slider { value = function() return v.x end, on_change = function(n) v.x = n end, fg = C.c },
    y.row { gap = 10,
      y.row { padding = { 7, 14 }, radius = 8, bg = C.hi, transition = 120, hover = { bg = "#3a3f4c" },
        on_click = function(e) menu:toggle(e.node) end, y.text "Buka menu" },
      -- saklar
      y.stack { width = 44, height = 24, radius = 12, transition = 160, bg = function() return v.on and C.c or "#4a4f5c" end,
        on_click = function() v.on = not v.on end,
        y.box { width = 18, height = 18, radius = 9, bg = "#ffffff", y = 3, transition = 160, x = function() return v.on and 23 or 3 end } },
    } }
end

-- 6. Animasi terus-menerus (pakai CPU selama terlihat, jadi seperlunya saja)
local function wave()
  local t = y.state { v = 0 }
  y.animate { from = 0, to = 2 * math.pi, duration = 2600, easing = "linear", loop = true, on = function(v) t.v = v end }
  return y.canvas { draw = function(c, w, h)
    for k, col in ipairs { C.a, C.b, C.d } do
      c:new_path()
      for x = 0, w, 4 do c:line_to(x, h / 2 + math.sin(x / 26 + t.v + k * 1.7) * (h / 2 - 6) * (0.4 + k * 0.18)) end
      c:color(y.alpha(col, 0.85)):line_width(2.5):join("round"):stroke()
    end
  end }
end

y.window { title = "Galeri Yazna", class = "yazna-galeri", width = 860, height = 480, on_close = y.quit, build = function()
  return y.box { bg = C.bg, padding = 20, y.grid { columns = 3, gap = 14, 
    card("kanvas", clock()), card("putar, skala, geser", transforms()), card("scroll", list()),
    card("posisi bebas + drag", drag()), card("markup, slider, menu, saklar", controls()), card("animasi", wave()) } }
end }
