-- runtime/yazna.lua — API publik Yazna. Ditanam ke binary saat build.
-- Bagian: state reaktif · widget · window · waktu & proses · layanan · pesan
local _c = ...
local y = {}
yazna = y

---------------------------------------------------------------- state reaktif
-- Mirip property binding QML: fungsi yang membaca state otomatis dijalankan
-- ulang saat state itu berubah. Hasilnya dikumpulkan & dijalankan sekali per
-- putaran event loop.

local current, scope          -- efek yang sedang berjalan, scope pemilik
local queue, qn = {}, 0

local function report(err)
  io.stderr:write("yazna: lua: ", debug.traceback(tostring(err), 2), "\n")
end

local function track(subs, k)
  if not current or current.dead then return end
  local s = subs[k]
  if not s then s = {}; subs[k] = s end
  if not s[current] then s[current] = true; current.deps[s] = true end
end

local function notify(s)
  if not s then return end
  for e in pairs(s) do
    if not e.queued and not e.dead then e.queued = true; qn = qn + 1; queue[qn] = e end
  end
end

local function untrack(e)
  for s in pairs(e.deps) do s[e] = nil; e.deps[s] = nil end
end

local dispose
local host                    -- popup atau window yang isinya sedang dibuat; diingat tiap efek supaya isi yang dibuat ulang tetap tahu pemiliknya
local function run(e)
  untrack(e)
  if e.scope then dispose(e.scope); e.scope = nil end
  local pc, ps, ph = current, scope, host
  local s = {}
  current, scope, host = e, s, e.host
  xpcall(e.fn, report)
  current, scope, host = pc, ps, ph
  if #s > 0 then e.scope = s end       -- efek/widget yang dibuat di dalamnya ikut dibuang nanti
end

local function own(x) if scope then scope[#scope + 1] = x end return x end

function dispose(s)
  for i = #s, 1, -1 do
    local x = s[i]
    s[i] = nil
    if type(x) == "function" then x()
    else
      x.dead = true
      untrack(x)
      if x.scope then dispose(x.scope); x.scope = nil end
    end
  end
end

-- jalankan fn dengan scope baru; semua efek/timer di dalamnya milik scope itu
local function in_scope(fn, ...)
  local s, ps, pc = {}, scope, current
  scope, current = s, nil
  local ok, r = xpcall(fn, report, ...)
  scope, current = ps, pc
  if not ok then dispose(s); return nil, {} end
  return r, s
end

function y.effect(fn)
  local e = own { fn = fn, deps = {}, host = host }
  run(e)
  return function() e.dead = true; untrack(e); if e.scope then dispose(e.scope); e.scope = nil end end
end

function y.state(init)
  local vals, subs = {}, {}
  for k, v in pairs(init or {}) do vals[k] = v end
  return setmetatable({}, {
    __index = function(_, k) track(subs, k); return vals[k] end,
    __newindex = function(_, k, v)
      if vals[k] ~= v then vals[k] = v; notify(subs[k]) end
    end,
  })
end

-- baca state tanpa membuat ketergantungan
function y.untracked(fn)
  local pc = current; current = nil
  local r = fn(); current = pc
  return r
end

local function flush()
  local i, budget = 1, 10000
  while i <= qn do
    local e = queue[i]
    queue[i] = false
    if e then
      e.queued = false
      if not e.dead then run(e) end
    end
    i, budget = i + 1, budget - 1
    if budget == 0 then
      report("efek saling memicu tanpa henti (state yang dibaca juga ditulis di efek yang sama?)")
      for j = i, qn do if queue[j] then queue[j].queued = false end end
      break
    end
  end
  if qn > 256 then queue = {} else for j = 1, qn do queue[j] = nil end end
  qn = 0
end

---------------------------------------------------------------- widget
local EV = { on_click = 0, on_scroll = 1, on_enter = 2, on_leave = 3, on_drag = 4, on_release = 5, on_motion = 6,
  on_drag_over = 8, on_drag_away = 9 }       -- file dari aplikasi lain sedang diseret di atas widget
y.defaults = { font = "Sans", size = 13, fg = "#e6e6e6" }

function y.config(t)
  for k, v in pairs(t) do
    if k == "fps" or k == "memory_limit" then _c.config(k, v)
    elseif k == "font" or k == "size" or k == "fg" or k == "icon_theme" then y.defaults[k] = v
    else error("yazna.config: '" .. tostring(k) .. "' tidak dikenal", 2) end
  end
end

local function free_node(n) _c.free(n.id) end

local function build_children(n, fn)
  local kids = {}
  y.effect(function()
    for i = 1, #kids do free_node(kids[i]); kids[i] = nil end
    for _, c in ipairs(fn() or {}) do
      if c then _c.add(n.id, c.id); kids[#kids + 1] = c end
    end
  end)
end

-- Daftar ber-kunci: node lama dipertahankan & diperbarui, bukan dibuat ulang.
-- Itu yang membuat transisi tetap mulus saat daftar berubah.
local function build_each(n, spec)
  local live, key = {}, spec.key or "index"
  y.effect(function()
    local items, seen = spec.items() or {}, {}
    for i = 1, #items do
      local it = items[i]
      local k = type(it) == "table" and it[key] or it
      if seen[k] then error("each: kunci ganda '" .. tostring(k) .. "'") end
      local slot = live[k]
      if slot then
        if type(it) == "table" then for f, v in pairs(it) do slot.item[f] = v end end
      else
        slot = { item = type(it) == "table" and y.state(it) or it }
        slot.node, slot.scope = in_scope(spec.build, slot.item)
        live[k] = slot
      end
      seen[k] = i
    end
    local order = {}
    for k, slot in pairs(live) do
      if not seen[k] then
        dispose(slot.scope)
        if slot.node then free_node(slot.node) end
        live[k] = nil
      elseif slot.node then order[seen[k]] = slot end
    end
    local moved = false
    for i = 1, #items do if order[i] and order[i].pos ~= i then moved = true end end
    if moved then
      for i = 1, #items do
        if order[i] then order[i].pos = i; _c.add(n.id, order[i].node.id) end
      end
    end
  end)
  own(function() for k, s in pairs(live) do dispose(s.scope); live[k] = nil end end)
end

local function event(n, fn)
  return function(_, button, x, yy, w, h)
    fn { node = n, button = button, dir = button, x = x, y = yy, w = w, h = h }
  end
end

local function apply(n, p, skip)
  local id = n.id
  local hover = p.hover
  local hs = hover and y.state { on = false }
  if p.transition then _c.set(id, "transition", p.transition) end
  if p.points then _c.set(id, "points", p.points) end
  if p.markup then _c.set(id, "markup", true) end      -- harus sebelum text
  if p.easing then _c.set(id, "easing", p.easing) end
  local tip = p.tooltip and y._tooltip(n, p.tooltip)
  for k, v in pairs(p) do
    if type(k) == "number" or k == "hover" or k == "children" or k == "each" or k == "points"
      or k == "transition" or k == "ref" or k == "pixels" or k == "tooltip" or k == "markup" or (skip and skip[k]) then
      -- ditangani terpisah
    elseif EV[k] then
      if not ((hover or tip) and (k == "on_enter" or k == "on_leave")) then _c.on(id, EV[k], event(n, v)) end
    elseif hover and hover[k] ~= nil then
      local h = hover[k]
      y.effect(function()
        local src = hs.on and h or v
        if type(src) == "function" then src = src() end
        _c.set(id, k, src)
      end)
    elseif type(v) == "function" then
      y.effect(function() _c.set(id, k, v()) end)
    else
      _c.set(id, k, v)
    end
  end
  if hover then
    for k, h in pairs(hover) do
      if p[k] == nil then
        -- hanya warna yang punya nilai dasar wajar (transparan) bila tak ditulis
        if k ~= "bg" and k ~= "border" then error("hover." .. k .. ": tulis juga nilai dasarnya", 3) end
        y.effect(function()
          local src = hs.on and h or nil
          if type(src) == "function" then src = src() end
          _c.set(id, k, src)
        end)
      end
    end
  end
  if hover or tip then
    _c.on(id, EV.on_enter, function()
      if hs then hs.on = true end
      if tip then tip(true) end
      if p.on_enter then p.on_enter { node = n } end
    end)
    _c.on(id, EV.on_leave, function()
      if hs then hs.on = false end
      if tip then tip(false) end
      if p.on_leave then p.on_leave { node = n } end
    end)
  end
  for i = 1, table.maxn(p) do
    local c = p[i]
    if type(c) == "string" or type(c) == "number" then c = y.text(c) end
    if c then
      if type(c) ~= "table" or not c.id then error("anak ke-" .. i .. " bukan widget", 3) end
      _c.add(id, c.id)
    end
  end
  if p.children then build_children(n, p.children) end
  if p.each then build_each(n, p.each) end
  if p.pixels then
    local function put(v) if v then _c.pixels(id, v.width, v.height, v.stride, v.channels, v.data) end end
    if type(p.pixels) == "function" then y.effect(function() put(p.pixels()) end) else put(p.pixels) end
  end
  if p.ref then p.ref(n) end
  return n
end

local Node = {}
Node.__index = Node
-- ubah properti langsung: node:set{ bg = "#fff" } atau node:set("value", 0.5)
function Node:set(k, v)
  if type(k) == "table" then for a, b in pairs(k) do _c.set(self.id, a, b) end
  else _c.set(self.id, k, v) end
  return self
end
function Node:rect() return _c.rect(self.id) end
function Node:redraw() _c.redraw(self.id) end            -- kanvas
function Node:scroll(px) return _c.scroll(self.id, px) end
function Node:reveal() _c.reveal(self.id) end            -- gulir induknya sampai node ini terlihat

local BOX, TEXT, IMAGE, BAR, ARC, GRAPH, TRAY, CANVAS = 0, 1, 2, 3, 4, 5, 6, 7
local function make(t, p, dir)
  local n = setmetatable({ id = _c.node(t) }, Node)
  if dir then _c.set(n.id, "dir", dir) end
  return apply(n, p)
end

function y.row(p) return make(BOX, p, "row") end
function y.column(p)
  if p.align == nil then p.align = "stretch" end
  return make(BOX, p, "column")
end
function y.stack(p) return make(BOX, p, "stack") end
function y.box(p) return make(BOX, p, "stack") end
function y.spacer(w) return make(BOX, w and { width = w } or { grow = 1 }) end
function y.image(p) return make(IMAGE, p) end
function y.bar(p) return make(BAR, p) end
function y.arc(p) return make(ARC, p) end
-- Wadah yang bisa digulir; batasi dengan height atau max_height.
function y.scroll(p) p.scroll = true; return y.column(p) end
-- Anak-anak disusun dalam `columns` kolom sama lebar.
function y.grid(p)
  local cols, gap, kids = p.columns or 2, p.gap or 0, {}
  p.columns = nil
  for i = 1, table.maxn(p) do if p[i] then kids[#kids + 1] = p[i] end; p[i] = nil end
  local items = p.children
  local function rows(list)
    local r = {}
    for i = 1, #list, cols do
      local row = { gap = gap, align = "stretch", uniform = true }
      for j = 0, cols - 1 do row[j + 1] = y.column { grow = 1, list[i + j] or false } end
      r[#r + 1] = y.row(row)
    end
    return r
  end
  if items then p.children = function() return rows(items()) end
  else for i, r in ipairs(rows(kids)) do p[i] = r end end
  return y.column(p)
end

-- Gambar bebas: draw(c, w, h). State yang dibaca di dalamnya dilacak, jadi
-- kanvas digambar ulang sendiri saat datanya berubah.
function y.canvas(p)
  local draw = p.draw or error("canvas: butuh draw = function(c, w, h) ... end", 2)
  p.draw = nil
  local n = make(CANVAS, p)
  local e = own { deps = {} }
  e.fn = function() if e.c then draw(e.c, e.w, e.h) else _c.redraw(n.id) end end
  _c.on(n.id, 7, function(c, w, h)
    if e.dead then return end
    e.c, e.w, e.h = c, w, h
    run(e)
    e.c = nil
  end)
  return n
end

function y.tray(p) return make(TRAY, p or {}) end

-- Slider: on_change(v) dipanggil selama digeser, on_done(v) saat dilepas.
-- Selama digeser, posisinya mengikuti mouse, bukan `value` (yang bisa telat).
function y.slider(p)
  local change, done, value = p.on_change, p.on_done, p.value
  p.on_change, p.on_done, p.value = nil, nil, nil
  p.knob, p.thickness = p.knob or 14, p.thickness or 6
  p.height = p.height or p.knob
  p.bg, p.fg = p.bg or "#ffffff22", p.fg or y.defaults.fg
  local last, dragging = 0, y.state { on = false }
  local n
  p.on_drag = function(e)
    dragging.on = true
    local v = (e.x - p.knob / 2) / math.max(1, e.w - p.knob)
    v = v < 0 and 0 or v > 1 and 1 or v
    last = v
    _c.set(n.id, "transition", 0)
    _c.set(n.id, "value", v)
    if change then change(v) end
  end
  p.on_release = function() dragging.on = false; if done then done(last) end end
  if change and not p.on_scroll then       -- di dalam y.scroll, roda mouse menggulir halamannya, bukan mengubah nilai
    p.soft_wheel = true
    p.on_scroll = function(e)
      local v = type(value) == "function" and y.untracked(value) or last
      last = math.max(0, math.min(1, (v or 0) + e.dir * 0.05))
      change(last)
      if done then done(last) end
    end
  end
  n = make(BAR, p)
  y.effect(function()
    local v = value
    if type(v) == "function" then v = v() end
    if not dragging.on and v then last = v; _c.set(n.id, "value", v) end
  end)
  return n
end
function y.graph(p) return make(GRAPH, p) end
function y.text(p)
  if type(p) ~= "table" then p = { text = p } end
  if p[1] ~= nil then p.text = p[1]; p[1] = nil end
  local d = y.defaults
  if p.font == nil then p.font = d.font end
  if p.size == nil then p.size = d.size end
  if p.fg == nil then p.fg = d.fg end
  if p.text == nil then p.text = "" end
  return make(TEXT, p)
end

---------------------------------------------------------------- kolom teks
-- Hanya aktif di dalam popup/overlay yang memegang keyboard.
local popups = {}             -- popup terbuka, yang terbaru di akhir
local function top_popup() return popups[#popups] end

local function prev_char(s, i) repeat i = i - 1 until i <= 0 or s:byte(i + 1) < 128 or s:byte(i + 1) >= 192; return i < 0 and 0 or i end
local function next_char(s, i)
  if i >= #s then return #s end
  repeat i = i + 1 until i >= #s or s:byte(i + 1) < 128 or s:byte(i + 1) >= 192
  return i
end

function y.input(p)
  local s = y.state { text = p.text or "", pos = #(p.text or ""), focus = false }
  local self = { state = s }
  local d = y.defaults
  local font, size, weight, fg = p.font or d.font, p.size or d.size, p.weight or 400, p.fg or d.fg
  local box = {}
  for k, v in pairs(p) do box[k] = v end
  for _, k in ipairs { "text", "font", "size", "weight", "fg", "placeholder", "placeholder_fg", "password", "on_change", "on_submit", "autofocus" } do box[k] = nil end
  local function shown() return p.password and ("•"):rep(select(2, s.text:gsub("[^\128-\191]", ""))) or s.text end
  box[1] = y.text { font = font, size = size, weight = weight, fg = fg, text = shown,
    caret = function()
      if not s.focus then return s.text == "" and 0 or -1 end
      if p.password then return 3 * select(2, s.text:sub(1, s.pos):gsub("[^\128-\191]", "")) end
      return s.pos
    end }
  box[2] = y.text { font = font, size = size, fg = p.placeholder_fg or "#ffffff66", text = p.placeholder or "", padding = { 0, 4 },
    visible = function() return s.text == "" end }
  box.on_click = function(e)
    if self.owner then self.owner:focus(self) end
    if p.on_click then p.on_click(e) end
  end
  local n = y.stack(box)
  self.node = n

  local function edit(text, pos)
    local changed = text ~= s.text
    s.text, s.pos = text, pos
    if changed and p.on_change then p.on_change(text) end
  end
  function n:get() return y.untracked(function() return s.text end) end
  function n:set_text(t) edit(t, #t) end
  function self:insert(t)
    t = t:gsub("[%c\127]+", " ")
    edit(s.text:sub(1, s.pos) .. t .. s.text:sub(s.pos + 1), s.pos + #t)
  end
  function self:key(e)
    local t, i, k = s.text, s.pos, e.key
    if e.ctrl then
      if k == "a" then s.pos = 0
      elseif k == "e" then s.pos = #t
      elseif k == "u" then edit(t:sub(i + 1), 0)
      elseif k == "k" then edit(t:sub(1, i), i)
      elseif k == "w" or k == "BackSpace" then
        local l = t:sub(1, i):gsub("%s+$", ""):gsub("[^%s]+$", "")
        edit(l .. t:sub(i + 1), #l)
      elseif k == "v" then _c.paste(self.owner.win, function(x) if not self.closed then self:insert(x) end end)
      else return false end
    elseif k == "BackSpace" then local j = prev_char(t, i); edit(t:sub(1, j) .. t:sub(i + 1), j)
    elseif k == "Delete" then edit(t:sub(1, i) .. t:sub(next_char(t, i) + 1), i)
    elseif k == "Left" then s.pos = prev_char(t, i)
    elseif k == "Right" then s.pos = next_char(t, i)
    elseif k == "Home" then s.pos = 0
    elseif k == "End" then s.pos = #t
    elseif k == "Return" or k == "KP_Enter" then if p.on_submit then p.on_submit(t) else return false end
    elseif e.text ~= "" and not e.alt and e.text:byte() >= 32 and e.text:byte() ~= 127 then self:insert(e.text)
    else return false end
    return true
  end
  own(function() self.closed = true end)
  local h = host or top_popup()
  if h then
    self.owner = h
    h.inputs[#h.inputs + 1] = self
    own(function()
      for i = #h.inputs, 1, -1 do if h.inputs[i] == self then table.remove(h.inputs, i) end end
      if h.focused == self then h.focused = nil; if h.inputs[1] then h:focus(h.inputs[1]) end end
    end)
    if h.is_open and (p.autofocus or not h.focused) then h:focus(self) end       -- belum terbuka: lihat h:open
  end
  return n
end

---------------------------------------------------------------- window
local SIDE = { top = 0, bottom = 1, left = 2, right = 3 }
local EDGE = { top = 0, bottom = 1, left = 2, right = 3 }
local WIN = { edge = 1, monitor = 1, margin = 1, reserve = 1, layer = 1, anchor = 1, height = 1, width = 1, on_close = 1 }

local function margins(o, m)
  if type(m) == "table" then
    if #m >= 4 then o.mt, o.mr, o.mb, o.ml = m[1], m[2], m[3], m[4]
    else o.mt, o.mr, o.mb, o.ml = m[1], m[2] or m[1], m[1], m[2] or m[1] end
  elseif m then o.mt, o.mr, o.mb, o.ml = m, m, m, m end
end

-- Panel yang menempel di tepi layar dan mendorong window lain.
function y.panel(p)
  local edge = EDGE[p.edge or "top"] or error("panel: edge harus top/bottom/left/right", 2)
  local hor = edge < 2
  local n = setmetatable({ id = _c.node(BOX) }, Node)
  _c.set(n.id, "dir", p.dir or (hor and "row" or "column"))
  apply(n, p, WIN)
  local res = p.reserve
  local o = { root = n.id, kind = 0, edge = edge, monitor = p.monitor or 1, size = hor and p.height or p.width,
    reserve = res == nil and -1 or res == true and -1 or res or 0, below = p.layer == "below" }
  margins(o, p.margin)
  n.win = _c.window(o)
  return n
end

local ANCHOR = { ["top-left"] = { 0, 0 }, top = { 1, 0 }, ["top-right"] = { 2, 0 }, left = { 0, 1 }, center = { 1, 1 },
  right = { 2, 1 }, ["bottom-left"] = { 0, 2 }, bottom = { 1, 2 }, ["bottom-right"] = { 2, 2 } }

-- Handle untuk window yang hanya ada saat dibuka; ditutup = memorinya dilepas.
local function transient(open_fn)
  local h = { is_open = false }
  function h:close()
    if not self.is_open then return end
    self.is_open, self.focused = false, nil
    dispose(self.scope)
    _c.window_free(self.win)
    if self.after_close then self.after_close() end
  end
  function h:open(anchor)
    if self.is_open then self:close() end
    self.inputs, self.focused = {}, nil
    local ph = host
    host = self
    local win, s = in_scope(open_fn, self, anchor)
    host = ph
    if not win then return end
    self.win, self.scope, self.is_open = win, s, true
    if self.inputs[1] then self:focus(self.inputs[1]) end
  end
  function h:focus(i)
    if self.focused then self.focused.state.focus = false end
    self.focused = i
    i.state.focus = true
  end
  -- true: semua tombol masuk ke on_key, juga Super dan pintasan milik window manager
  function h:capture(on) if self.is_open then _c.capture(self.win, on) end end
  -- urutan: on_key milik config, kolom teks, lalu Tab dan Escape
  function h:key(on_key, key, text, ctrl, shift, alt, super)
    if not self.is_open then return end
    local e = { key = key, text = text, ctrl = ctrl, shift = shift, alt = alt, super = super }
    if on_key and on_key(e) then return end
    if not self.is_open then return end
    if self.focused and self.focused:key(e) then return end
    if key == "Escape" then self:close()
    elseif (key == "Tab" or key == "ISO_Left_Tab") and #self.inputs > 1 then
      for i, x in ipairs(self.inputs) do
        if x == self.focused then
          self:focus(self.inputs[(i - 1 + (key == "Tab" and 1 or -1)) % #self.inputs + 1])
          break
        end
      end
    end
  end
  function h:toggle(anchor) if self.is_open then self:close() else self:open(anchor) end end
  own(function() h:close() end)
  return h
end

-- Overlay: OSD, notifikasi, widget desktop (layer="below"). Isi dibuat oleh p.build.
function y.overlay(p)
  local a = ANCHOR[p.anchor or "center"] or error("overlay: anchor tidak dikenal", 2)
  local h
  h = transient(function()
    local root = y.untracked(p.build)
    local o = { root = root.id, kind = 1, monitor = p.monitor or 1, ax = a[1], ay = a[2], below = p.layer == "below",
      click_through = p.click_through }
    margins(o, p.margin)
    return _c.window(o)
  end)
  h.after_close = p.on_close
  if p.when then
    -- terbuka selama when() bernilai benar
    y.effect(function() if p.when() then if not h.is_open then h:open() end else h:close() end end)
  elseif p.open ~= false then h:open() end
  -- tampil sebentar lalu hilang; dipanggil lagi = waktunya diperpanjang
  function h:flash(sec)
    if not self.is_open then self:open() end
    if self.timer then _c.cancel(self.timer) end
    self.timer = _c.timer((sec or 1.5) * 1000, function() self.timer = nil; self:close() end)
  end
  return h
end

local function close_above(win)
  for i = #popups, 1, -1 do
    if popups[i].win == win then return end
    popups[i]:close()
  end
end
-- Popup menempel ke sebuah widget: popup:toggle(e.node). Klik di luar menutupnya.
function y.popup(p)
  local h
  h = transient(function(self, anchor)
    local x, yy, w, hh, from = 0, 0, 0, 0, nil
    if anchor then x, yy, w, hh, from = _c.rect(anchor.id) end
    close_above(from)                   -- jangkar di dalam popup lain = submenu: induknya tetap terbuka
    local root = y.untracked(p.build)
    local o = { root = root.id, kind = 2, grab = true, arx = x, ary = yy, arw = w, arh = hh,
      keyboard = p.keyboard ~= false, side = SIDE[p.side or "bottom"],
      on_key = function(...) self:key(p.on_key, ...) end,
      on_close = function() self:close() end }
    if p.anchor then                    -- mengambang di posisi layar, bukan menempel ke widget
      local a = ANCHOR[p.anchor] or error("popup: anchor tidak dikenal")
      o.kind, o.ax, o.ay, o.monitor = 1, a[1], a[2], p.monitor or 1
    end
    margins(o, p.margin or 6)
    popups[#popups + 1] = self
    return _c.window(o)
  end)
  h.after_close = function()
    for i = #popups, 1, -1 do if popups[i] == h then table.remove(popups, i) end end
    if p.on_close then p.on_close() end
  end
  return h
end

-- Window biasa yang dikelola WM: bisa difokus, dipindah, di-tile.
function y.window(p)
  local h
  h = transient(function(self)
    local root = y.untracked(p.build)
    if p.width then _c.set(root.id, "width", p.width) end
    if p.height then _c.set(root.id, "height", p.height) end
    local title = p.title or "yazna"
    local o = { root = root.id, kind = 3, keys = true, resizable = p.resizable ~= false, class = p.class,
      title = type(title) == "string" and title or y.untracked(title),
      on_key = function(...) self:key(p.on_key or function(e) return e.key == "Escape" and not p.escape end, ...) end,
      on_close = function() self:close() end }
    local win = _c.window(o)
    if type(title) == "function" then y.effect(function() _c.title(win, title()) end) end
    return win
  end)
  h.after_close = p.on_close
  if p.open ~= false then h:open() end
  return h
end

---------------------------------------------------------------- tooltip
-- Ganti fungsi ini untuk mengubah tampilannya.
function y.tooltip_style(text)
  return y.box { bg = "#101216", border = "#ffffff1c", radius = 7, padding = { 5, 9 }, y.text { text = text, size = 12 } }
end
function y._tooltip(n, text)
  local timer, win, s
  local function hide()
    if timer then _c.cancel(timer); timer = nil end
    if win then dispose(s); _c.window_free(win); win = nil end
  end
  own(hide)
  return function(on)
    hide()
    if not on then return end
    timer = _c.timer(500, function()
      timer = nil
      local t = type(text) == "function" and y.untracked(text) or text
      if not t or t == "" then return end
      local x, yy, w, hh = _c.rect(n.id)
      if not x then return end
      win, s = in_scope(function()
        local root = y.tooltip_style(t)
        return _c.window { root = root.id, kind = 2, click_through = true, mt = 6, mr = 4, ml = 4, arx = x, ary = yy, arw = w, arh = hh }
      end)
    end)
  end
end

---------------------------------------------------------------- kartu saat hover
-- Satu kartu dipakai bersama banyak widget. Muncul setelah pointer diam sebentar, tetap
-- terbuka selama pointer ada di widget atau di kartunya, dan langsung berpindah bila
-- pointer pindah ke widget sebelahnya. Tidak merebut keyboard maupun klik.
--   local k = y.hover_card { delay = 400, build = function(isi) return node end }
--   on_enter = function(e) k:enter(e.node, isi) end, on_leave = function() k:leave() end
function y.hover_card(p)
  local k = { is_open = false }
  local timer, win, s
  local function cancel() if timer then _c.cancel(timer); timer = nil end end
  function k:close()
    cancel()
    self.node = nil
    if not win then return end
    local w = win
    win, self.is_open = nil, false
    dispose(s)
    _c.window_free(w)
    if p.on_close then p.on_close() end
  end
  function k:leave()
    cancel()
    timer = _c.timer(p.grace or 250, function() timer = nil; self:close() end)
  end
  function k:show(node, ...)
    if #popups > 0 then return end           -- menu sedang terbuka
    self:close()
    local x, yy, w, hh = _c.rect(node.id)
    if not x then return end
    self.node = node
    win, s = in_scope(function(...)
      local args, n = { ... }, select("#", ...)
      local inner = y.untracked(function() return p.build(unpack(args, 1, n)) end)
      if not inner then return nil end
      local function away() self:leave() end
      local root = y.box { on_enter = cancel, on_leave = away, on_drag_over = cancel, on_drag_away = away, inner }
      return _c.window { root = root.id, kind = 2, side = SIDE[p.side or "bottom"], mt = p.gap or 6, mb = p.gap or 6, ml = 4, mr = 4,
        arx = x, ary = yy, arw = w, arh = hh }
    end, ...)
    self.is_open = win ~= nil
    if not win then self.node = nil end
  end
  function k:enter(node, ...)
    cancel()
    if self.node == node and win then return end
    if win then return self:show(node, ...) end
    local args, n = { ... }, select("#", ...)
    timer = _c.timer(p.delay or 400, function() timer = nil; self:show(node, unpack(args, 1, n)) end)
  end
  own(function() k:close() end)
  return k
end

---------------------------------------------------------------- layar kunci
-- Dipakai di lock.lua, dijalankan dengan `yazna lock`. Password tidak pernah
-- sampai ke sini; yang ada hanya panjang ketikan dan statusnya.
y.lock = y.state { length = 0, status = "idle", fails = 0, caps = false, active = _c.locked() }
function y.lock_screen(p)
  if _c.locked() then
    for i, m in ipairs(_c.monitors()) do
      _c.window { root = p.build(m).id, kind = 4, monitor = i }
    end
    return
  end
  -- `yazna -c lock.lua` tanpa mengunci: pratinjau di window biasa
  local st = y.lock
  y.window { title = "Pratinjau layar kunci", width = 960, height = 540, class = "yazna-lock-preview",
    build = function() return p.build { index = 1, x = 0, y = 0, width = 960, height = 540, name = "pratinjau", primary = true } end,
    on_close = function() _c.quit() end,
    on_key = function(e)
      if e.key == "Return" then
        st.status, st.length = "checking", 0
        y.after(0.8, function() st.status, st.fails = "wrong", st.fails + 1 end)
        y.after(2.6, function() st.status = "idle" end)
      elseif e.key == "BackSpace" then st.length = math.max(0, st.length - 1)
      elseif e.text ~= "" and e.text:byte() >= 32 then st.length = st.length + 1 end
      return true
    end }
end
local function on_lock(length, status, fails, caps)
  local l = y.lock
  l.length, l.status, l.fails, l.caps = length, status, fails, caps
end

y.monitors = _c.monitors

---------------------------------------------------------------- waktu & proses
local function cancel_fn(id)
  local f = function() _c.cancel(id) end
  own(f)
  return f
end
y.version = _c.version
function y.after(sec, fn) return cancel_fn(_c.timer(sec * 1000, fn)) end
-- langsung jalan sekali, lalu tiap `sec` detik, sejajar jam dinding
function y.every(sec, fn)
  local id = _c.timer(sec * 1000, fn, true, true)
  local c = cancel_fn(id)
  fn()
  return c
end

-- kunci layar; `lalu` dijalankan setelah layar benar-benar terkunci: y.lock_now("systemctl suspend")
function y.lock_now(after)
  local exe = "'" .. _c.exe():gsub(" %(deleted%)$", ""):gsub("'", "'\\''") .. "'"
  _c.exec(exe .. " lock" .. (after and " && " .. after or ""))
end
function y.exec(cmd) _c.exec(cmd) end                 -- lepas; untuk membuka aplikasi
function y.listen(cmd, fn) _c.spawn(cmd, fn, true) end -- fn(baris) untuk tiap baris output
y.read = _c.read
y.files = _c.list                                     -- nama isi folder, atau nil

local function resume(co, ...)
  local ok, err = coroutine.resume(co, ...)
  if not ok then io.stderr:write("yazna: lua: ", debug.traceback(co, tostring(err)), "\n") end
end
function y.run(fn) resume(coroutine.create(fn)) end
local function in_run(name)
  return coroutine.running() or error(name .. "() harus dipanggil di dalam yazna.run()", 3)
end
function y.sleep(sec)
  local co = in_run("sleep")
  _c.timer(sec * 1000, function() resume(co) end)
  coroutine.yield()
end
-- spawn(cmd)      di dalam run(): menunggu, mengembalikan output, kode_keluar
-- spawn(cmd, fn)  di mana saja:   fn(output, kode_keluar)
function y.spawn(cmd, fn)
  if fn then _c.spawn(cmd, fn); return end
  local co = in_run("spawn")
  _c.spawn(cmd, function(out, code) resume(co, out, code) end)
  return coroutine.yield()
end

local ticks = y.state { [1] = 0, [60] = 0 }
local ticking = {}
-- y.clock("%H:%M") -> fungsi reaktif. Hanya bangun tiap detik bila formatnya butuh.
function y.clock(fmt)
  local every = fmt:find("%%[STscrX+]") and 1 or 60
  if not ticking[every] then
    ticking[every] = true
    _c.timer(every * 1000, function() ticks[every] = ticks[every] + 1 end, true, true)
  end
  return function() local _ = ticks[every]; return os.date(fmt) end
end

---------------------------------------------------------------- layanan sistem
-- Poller baru menyala saat field-nya pertama kali dibaca.
local sys = y.state {}
local function num(path) return tonumber((_c.read(path) or ""):match("%-?%d+")) end

local last_idle, last_total
local function poll_cpu()
  local s = _c.read("/proc/stat")
  if not s then return end
  local total, idle, i = 0, 0, 0
  for v in s:match("^cpu%s+([^\n]+)"):gmatch("%d+") do
    i = i + 1
    if i <= 8 then total = total + v end
    if i == 4 or i == 5 then idle = idle + v end
  end
  if last_total and total > last_total then sys.cpu = 1 - (idle - last_idle) / (total - last_total) end
  last_idle, last_total = idle, total
end
local function poll_mem()
  local s = _c.read("/proc/meminfo") or ""
  local t, a = tonumber(s:match("MemTotal:%s+(%d+)")), tonumber(s:match("MemAvailable:%s+(%d+)"))
  if t and a then sys.mem, sys.mem_used, sys.mem_total = 1 - a / t, (t - a) / 1048576, t / 1048576 end
end
local bat
local poll_bat
function poll_bat()
  if bat == nil then
    bat = false
    for i = 0, 3 do
      for _, n in ipairs { "BAT", "CMB", "BATT" } do
        local d = "/sys/class/power_supply/" .. n .. i
        if num(d .. "/capacity") then bat = d; break end
      end
      if bat then break end
    end
  end
  if not bat then return end
  if not y.bus_battery then           -- UPower memberi tahu saat charger dicabut/dicolok
    y.bus_battery = true
    y.bus.on { bus = "system", iface = "org.freedesktop.DBus.Properties", member = "PropertiesChanged",
      path = "/org/freedesktop/UPower/devices/DisplayDevice", fn = function() poll_bat() end }
  end
  sys.battery = num(bat .. "/capacity")
  sys.charging = (_c.read(bat .. "/status") or ""):match("^%a+") == "Charging"
end
local function poll_temp()
  local best
  for i = 0, 9 do
    local t = num("/sys/class/thermal/thermal_zone" .. i .. "/temp")
    if t and (not best or t > best) then best = t end
  end
  sys.temp = best and best / 1000
end
local last_rx, last_tx, last_t
local function poll_net()
  local rx, tx, now = 0, 0, os.time()
  for l in (_c.read("/proc/net/dev") or ""):gmatch("[^\n]+") do
    local ifc, rest = l:match("^%s*([^:%s]+):%s*(.+)$")
    if ifc and ifc ~= "lo" and not ifc:match("^veth") and not ifc:match("^docker") and not ifc:match("^br") then
      local f = {}
      for v in rest:gmatch("%d+") do f[#f + 1] = tonumber(v) end
      rx, tx = rx + f[1], tx + f[9]
    end
  end
  if last_t and now > last_t then
    sys.net_down = math.max(0, rx - last_rx) / (now - last_t)
    sys.net_up = math.max(0, tx - last_tx) / (now - last_t)
  end
  last_rx, last_tx, last_t = rx, tx, now
end
local FIELD = { cpu = { poll_cpu, 2 }, mem = { poll_mem, 5 }, mem_used = { poll_mem, 5 }, mem_total = { poll_mem, 5 },
  battery = { poll_bat, 30 }, charging = { poll_bat, 30 }, temp = { poll_temp, 5 },
  net_down = { poll_net, 2 }, net_up = { poll_net, 2 } }
local started = {}
local ZERO = { cpu = 0, mem = 0, mem_used = 0, mem_total = 0, net_down = 0, net_up = 0 }
y.sys = setmetatable({}, { __index = function(_, k)
  local f = FIELD[k] or error("yazna.sys." .. tostring(k) .. " tidak ada", 2)
  if not started[f[1]] then
    started[f[1]] = true
    f[1]()
    _c.timer(f[2] * 1000, f[1], true, true)
  end
  local v = sys[k]
  if v == nil then return ZERO[k] end
  return v
end })

---------------------------------------------------------------- window manager (EWMH)
-- y.wm.desktops / current / title / class — sama untuk i3, openbox, dan lainnya.
-- y.wm.windows (id title class desktop focused urgent minimized) baru dikumpulkan bila dibaca.
local wm = y.state { desktops = {}, current = 1, title = "", class = "", tray = 0, windows = {} }
local want
y.wm = setmetatable({
  focus = function(id) _c.win_action(id, "focus") end,
  close = function(id) _c.win_action(id, "close") end,
  minimize = function(id) _c.win_action(id, "minimize") end,
  move = function(id, desktop) _c.win_action(id, "move", desktop) end,
}, { __index = function(_, k)
  if k == "windows" and not want then want = true; _c.want_windows() end
  return wm[k]
end })
local sig, wsig
local function on_wm(t)
  local p = {}
  for i, d in ipairs(t.desktops) do
    p[i] = d.name .. "\0" .. d.windows .. (d.urgent and "u" or "") .. (d.current and "c" or "")
  end
  p = table.concat(p, "\1")
  if p ~= sig then sig = p; wm.desktops = t.desktops end
  if t.windows then
    local q = {}
    for i, w in ipairs(t.windows) do
      w.focused = w.id == t.active
      q[i] = table.concat({ w.id, w.title, w.class, w.desktop, w.focused and 1 or 0, w.urgent and 1 or 0, w.minimized and 1 or 0 }, "\0")
    end
    q = table.concat(q, "\1")
    if q ~= wsig then wsig = q; wm.windows = t.windows end
  end
  wm.current, wm.title, wm.class, wm.tray = t.current, t.title, t.class, t.tray
end
function y.goto_desktop(i) _c.desktop(i) end

---------------------------------------------------------------- pesan: yazna msg <nama> ...
local handlers = {}
function y.on(name, fn) handlers[name] = fn end
y.stats, y.reload, y.quit = _c.stats, _c.reload, _c.quit
local function on_msg(s)
  local a = {}
  for part in (s .. "\31"):gmatch("(.-)\31") do a[#a + 1] = part end
  local name = table.remove(a, 1)
  if name == "close-popups" then close_above(nil); return "ok" end
  if name == "stats" and not handlers.stats then
    local keys, out, st = {}, {}, _c.stats()
    for k in pairs(st) do keys[#keys + 1] = k end
    table.sort(keys)
    for i, k in ipairs(keys) do out[i] = k .. "=" .. st[k] end
    return table.concat(out, "\n")
  end
  local h = handlers[name]
  if not h then return "error: tidak ada yazna.on('" .. name .. "')" end
  local r = h(unpack(a))
  return r == nil and "ok" or tostring(r)
end

---------------------------------------------------------------- kompatibilitas v0.1
-- config lama yang hanya memakai run/sleep/spawn/set_text tetap jalan.
local legacy
function y.set_text(s)
  if not legacy then
    legacy = y.state { text = "" }
    y.panel { height = 28, bg = "#1a1a26", padding = { 0, 8 }, y.text { text = function() return legacy.text end, fg = "#ffffff" } }
  end
  legacy.text = s
end

---------------------------------------------------------------- tombol global
-- y.bind("Super+space", fn): bekerja di WM apa pun, tanpa menyentuh config WM.
y.bind = _c.bind

---------------------------------------------------------------- modul malas
-- Dimuat saat namanya pertama kali disentuh.
local savers = {}             -- dipanggil sebelum reload dan sebelum keluar
local LAZY = { apps = "apps", icon = "apps", icon_path = "apps", launch = "apps", search = "apps", window_icon = "apps", window_app = "apps", window_preview = "preview", window_has_preview = "preview", svg = "apps",
  bus = "dbus", json = "json", i3 = "i3", persist = "extra", animate = "extra", mix = "extra", alpha = "extra",
  escape = "extra", palette = "extra", socket = "extra", process = "extra", watch = "extra", on_idle = "extra", menu = "extra",
  notifications = "notify", media = "media", audio = "audio", backlight = "audio" }
setmetatable(y, { __index = function(_, k)
  local m = LAZY[k]
  if not m then return nil end
  local ps, pc = scope, current
  scope, current = nil, nil             -- layanan hidup selama config, bukan milik popup yang memanggilnya
  local ok, err = pcall(_c.module(m), y, _c, own, savers)
  scope, current = ps, pc
  if not ok then error(err, 2) end
  return rawget(y, k)
end })

_c.hooks(flush, on_wm, on_msg, function() for _, f in ipairs(savers) do f() end end, on_lock)
