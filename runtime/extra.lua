-- extra.lua — alat bantu: animasi, warna, penyimpanan, proses, socket, menu.
local y, _c, own, savers = ...

---------------------------------------------------------------- animasi
local EASE = {
  linear = function(t) return t end,
  ["in"] = function(t) return t * t * t end,
  out = function(t) return 1 - (1 - t) ^ 3 end,
  ["in-out"] = function(t) return t < 0.5 and 4 * t ^ 3 or 1 - 4 * (1 - t) ^ 3 end,
  back = function(t) local u = 1 - t; return 1 - u * u * (2.7 * u - 1.7) end,
  spring = function(t) return t >= 1 and 1 or 1 - 2 ^ (-9 * t) * math.cos(t * 12) end,
}
-- y.animate { from = 0, to = 1, duration = 300, easing = "out", loop = true|"pingpong", on = fn(v), done = fn }
-- Untuk properti biasa, `transition` lebih ringan. Ini untuk hal lain, mis. kanvas.
-- Mengembalikan fungsi untuk menghentikannya. loop = CPU terus terpakai.
function y.animate(o)
  local a, b, ms = o.from or 0, o.to or 1, o.duration or 300
  local ease = EASE[o.easing or "out"] or error("animate: easing '" .. tostring(o.easing) .. "' tidak dikenal", 2)
  local t, step, id = 0, 1000 / _c.fps(), nil
  local function stop() if id then _c.cancel(id); id = nil end end
  id = _c.timer(step, function()
    t = t + step / ms
    if t >= 1 then
      if o.loop then
        t = t % 1
        if o.loop == "pingpong" then a, b = b, a end
      else
        stop()
        o.on(b)
        if o.done then o.done() end
        return
      end
    end
    o.on(a + (b - a) * ease(t))
  end, true)
  own(stop)
  o.on(a)
  return stop
end

---------------------------------------------------------------- warna & teks
local function rgba(c)
  local h = c:match("^#(%x+)$") or error("warna '" .. c .. "' tidak valid", 3)
  if #h <= 4 then h = h:gsub(".", "%0%0") end
  local r = {}
  for x in h:gmatch("%x%x") do r[#r + 1] = tonumber(x, 16) end
  r[4] = r[4] or 255
  return r
end
local function hex(r) return ("#%02x%02x%02x%02x"):format(r[1], r[2], r[3], r[4]) end
function y.mix(a, b, t)
  a, b = rgba(a), rgba(b)
  for i = 1, 4 do a[i] = math.floor(a[i] + (b[i] - a[i]) * t + 0.5) end
  return hex(a)
end
function y.alpha(c, a) c = rgba(c); c[4] = math.floor(a * 255 + 0.5); return hex(c) end
-- warna dominan sebuah gambar: { "#rrggbb", ... }, paling banyak dulu
function y.palette(path, n)
  local r = {}
  for i, c in ipairs(_c.palette(path, n or 6) or {}) do r[i] = ("#%02x%02x%02x"):format(c[1] * 255 + 0.5, c[2] * 255 + 0.5, c[3] * 255 + 0.5) end
  return r
end
function y.escape(s) return (tostring(s):gsub("[&<>]", { ["&"] = "&amp;", ["<"] = "&lt;", [">"] = "&gt;" })) end

---------------------------------------------------------------- state yang bertahan
local DIR = (os.getenv("XDG_STATE_HOME") or "") ~= "" and os.getenv("XDG_STATE_HOME") or (os.getenv("HOME") or "") .. "/.local/state"
local kept = {}
-- y.persist("nama", { nilai awal }): seperti y.state, tapi selamat dari reload dan restart.
-- { disk = false }: hanya selamat dari reload. Isinya harus bisa ditulis sebagai JSON.
function y.persist(name, init, opt)
  if kept[name] then return kept[name] end
  if not name:match("^[%w_%-]+$") then error("persist: nama hanya boleh huruf, angka, _ dan -", 2) end
  local disk = not opt or opt.disk ~= false
  local file = DIR .. "/yazna/" .. name .. ".json"
  local raw = _c.carry(name) or disk and _c.read(file) or nil
  local vals = {}
  for k, v in pairs(init or {}) do vals[k] = v end
  for k, v in pairs(raw and y.json.decode(raw) or {}) do vals[k] = v end
  local st, dirty, timer = y.state(vals), false, nil
  local function save()
    if timer then _c.cancel(timer); timer = nil end
    if not dirty then return end
    dirty = false
    local ok, s = pcall(y.json.encode, vals)
    if not ok then io.stderr:write("yazna: persist '", name, "': ", s, "\n"); return end
    _c.carry(name, s)
    if disk and not _c.write(file, s) then io.stderr:write("yazna: persist: gagal menulis ", file, "\n") end
  end
  savers[#savers + 1] = save
  kept[name] = setmetatable({}, { __index = st, __newindex = function(_, k, v)
    if vals[k] == v then return end
    vals[k], st[k], dirty = v, v, true
    if not timer then timer = _c.timer(1000, function() timer = nil; save() end) end
  end })
  return kept[name]
end

---------------------------------------------------------------- proses & socket
local Stream = {}
Stream.__index = Stream
function Stream:send(s) return _c.send(self.id, s) end
function Stream:finish() _c.eof(self.id) end            -- selesai menulis (EOF)
function Stream:close() _c.kill(self.id) end

local function by_line(fn)
  local rest = ""
  return function(d)
    rest = rest .. d
    local i = 1
    while true do
      local j = rest:find("\n", i, true)
      if not j then break end
      fn(rest:sub(i, j - 1))
      i = j + 1
    end
    rest = rest:sub(i)
  end
end
-- y.process { cmd = , on_line = | on_data = , on_exit = fn(kode) } -> :send(teks) :finish() :close()
function y.process(o)
  local feed = o.on_line and by_line(o.on_line) or o.on_data or function() end
  local id = _c.process(o.cmd, function(d, code) if d then feed(d) elseif o.on_exit then o.on_exit(code) end end)
  local h = id and setmetatable({ id = id }, Stream)
  if h then own(function() h:close() end) end
  return h
end
-- y.socket(path, fn(data)) -> objek, atau nil + pesan. fn(nil) saat terputus.
function y.socket(path, fn, opt)
  local feed = opt and opt.lines and by_line(fn) or fn
  local id, err = _c.socket(path, function(d) if d then feed(d) else fn(nil) end end)
  if not id then return nil, err end
  return setmetatable({ id = id }, Stream)
end
-- y.watch(path, fn): fn dipanggil saat file (atau isi folder) berubah
function y.watch(path, fn)
  local id, err = _c.watch(path, fn)
  if not id then return nil, err end
  local stop = function() _c.unwatch(id) end
  own(stop)
  return stop
end

-- y.on_idle(300, fn_diam, fn_kembali)
function y.on_idle(sec, away, back)
  local function wait()
    local ms = _c.idle()
    if not ms then return end                 -- server X tanpa ekstensi MIT-SCREEN-SAVER
    if ms < sec * 1000 then _c.timer(sec * 1000 - ms + 50, wait); return end
    away()
    local function watch()
      if (_c.idle() or 0) < 1500 then
        if back then back() end
        wait()
      else _c.timer(1000, watch) end
    end
    _c.timer(1000, watch)
  end
  wait()
end

---------------------------------------------------------------- menu
-- y.menu { { "Label", fn }, "-", { "Lainnya", menu = { ... } }, { "Mati", disabled = true } }
--   butir juga menerima icon = "firefox" (ikon aplikasi), svg = "lock" (folder icons/), check = true/false
--   m:open(e.node)   tempel ke widget       y.menu(items, { anchor = "center" }) untuk mengambang
y.menu_style = { width = 200, bg = "#16181d", fg = "#e6e6e3", dim = "#7d8290", hover = "#2b2f39", border = "#ffffff18", radius = 10 }
local function mark(p, color)              -- centang / panah: tiga titik yang disambung
  return y.canvas { width = 16, height = 16, draw = function(c)
    c:color(color):line_width(1.8):cap("round"):join("round"):move_to(p[1], p[2]):line_to(p[3], p[4]):line_to(p[5], p[6]):stroke()
  end }
end
function y.menu(items, opt)
  opt = opt or {}
  local s = setmetatable(opt.style or {}, { __index = y.menu_style })
  local root
  local pop
  pop = y.popup { side = opt.side, anchor = opt.anchor, margin = opt.margin or (opt.parent and { 4, 4, 4, 4 }) or 6, build = function()
    local list = { width = s.width, bg = s.bg, border = s.border, radius = s.radius, padding = 5, gap = 1 }
    for i, it in ipairs(type(items) == "function" and items() or items) do
      if it == "-" then list[i] = y.column { padding = { 4, 6 }, y.box { height = 1, bg = s.border } }
      else
        local sub = it.menu and y.menu(it.menu, { side = "right", parent = root or pop, style = opt.style })
        list[i] = y.row { height = 30, padding = { 0, 9 }, gap = 9, radius = s.radius - 4, bg = "#00000000",
          hover = not it.disabled and { bg = s.hover } or nil,
          on_click = not it.disabled and function(e)
            if sub then sub:toggle(e.node); return end
            root:close()
            if it[2] then it[2]() end
          end or function() end,
          it.check ~= nil and mark({ 3, 8, 6.5, 11.5, 13, 5 }, it.check and s.fg or "#00000000") or false,
          it.icon and y.icon(it.icon, 18) or it.svg and y.svg(it.svg, 18, { fg = s.fg }) or false,
          y.text { text = it[1], fg = it.disabled and s.dim or s.fg, grow = 1 },
          sub and mark({ 6, 4, 10, 8, 6, 12 }, s.dim) or false,
        }
      end
    end
    return y.column(list)
  end }
  root = opt.parent or pop
  return pop
end
