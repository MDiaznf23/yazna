-- apps.lua — aplikasi terpasang (.desktop), ikon tema, dan pencarian.
--   y.apps()               daftar { id, name, comment, icon, exec, terminal, categories, wmclass }
--   y.search("fire")       aplikasi yang cocok, yang paling sering dipakai di atas
--   y.launch(app)          jalankan
--   y.svg("wifi-4", 18)     ikon satu warna dari folder icons/
--   y.icon("firefox", 24)  widget gambar;  y.icon_path(nama, ukuran) path-nya saja
local y, _c = ...
local HOME = os.getenv("HOME") or ""
local function env(k, d) local v = os.getenv(k); return v and v ~= "" and v or d end
local DATA = { env("XDG_DATA_HOME", HOME .. "/.local/share") }
for d in env("XDG_DATA_DIRS", "/usr/local/share:/usr/share"):gmatch("[^:]+") do DATA[#DATA + 1] = d:gsub("/$", "") end

---------------------------------------------------------------- ikon
local function installed(n)
  if _c.mtime(HOME .. "/.icons/" .. n .. "/index.theme") then return true end
  for _, d in ipairs(DATA) do if _c.mtime(d .. "/icons/" .. n .. "/index.theme") then return true end end
end
local function theme_name()        -- tema yang disetel tapi belum terpasang dilewati
  if y.defaults.icon_theme and installed(y.defaults.icon_theme) then return y.defaults.icon_theme end
  for _, f in ipairs { env("XDG_CONFIG_HOME", HOME .. "/.config") .. "/gtk-3.0/settings.ini", HOME .. "/.gtkrc-2.0" } do
    local n = (_c.read(f) or ""):match('gtk%-icon%-theme%-name%s*=%s*"?([^"\n]+)')
    n = n and n:gsub("%s+$", "")
    if n and installed(n) then return n end
  end
  for _, n in ipairs { "Papirus", "Adwaita" } do
    if installed(n) then return n end
  end
  return "hicolor"
end

local BASES = { HOME .. "/.icons" }
for _, d in ipairs(DATA) do BASES[#BASES + 1] = d .. "/icons" end

-- daftar folder tema: { path, min, max, size }
local function load_theme(name, out, seen)
  if seen[name] then return end
  seen[name] = true
  local idx, roots = nil, {}
  for _, b in ipairs(BASES) do
    if _c.mtime(b .. "/" .. name) then
      roots[#roots + 1] = b .. "/" .. name
      idx = idx or _c.read(b .. "/" .. name .. "/index.theme")
    end
  end
  if not idx then return end
  local dirs = {}
  for sec, body in ("\n" .. idx):gmatch("\n%[([^%]\n]+)%]([^%[]*)") do
    local size = tonumber(body:match("\nSize%s*=%s*(%d+)"))
    if size and (tonumber(body:match("\nScale%s*=%s*(%d+)")) or 1) == 1 then
      local ty = body:match("\nType%s*=%s*(%a+)") or "Threshold"
      local lo, hi = size, size
      if ty == "Scalable" then
        lo, hi = tonumber(body:match("\nMinSize%s*=%s*(%d+)")) or size, tonumber(body:match("\nMaxSize%s*=%s*(%d+)")) or size
      end
      for _, r in ipairs(roots) do
        -- buang folder yang tidak ada sekarang, supaya pencarian nanti murah
        if _c.mtime(r .. "/" .. sec) then dirs[#dirs + 1] = { r .. "/" .. sec, lo, hi, size } end
      end
    end
  end
  out[#out + 1] = dirs
  for p in (idx:match("\nInherits%s*=%s*([^\n]+)") or ""):gmatch("[^,%s]+") do
    if p ~= "hicolor" then load_theme(p, out, seen) end
  end
end

local themes, cache = nil, {}
local EXT = { ".svg", ".png" }
local function find_icon(name, size)
  if name:sub(1, 1) == "/" then return _c.mtime(name) and name or nil end
  if name:find("/", 1, true) then return nil end
  name = name:gsub("%.png$", ""):gsub("%.svg$", ""):gsub("%.xpm$", "")
  if not themes then
    themes = {}
    local seen = {}
    load_theme(theme_name(), themes, seen)
    load_theme("hicolor", themes, seen)
  end
  for _, dirs in ipairs(themes) do
    local best, dist
    for i = 1, #dirs do
      local d = dirs[i]
      -- lebih kecil dari yang diminta = buram, jadi dihukum lebih berat
      local far = size < d[2] and d[2] - size or size > d[3] and (size - d[3]) * 4 or 0
      if not dist or far < dist then
        for _, e in ipairs(EXT) do
          local f = d[1] .. "/" .. name .. e
          if _c.mtime(f) then best, dist = f, far; break end
        end
        if dist == 0 then return best end
      end
    end
    if best then return best end
  end
  for _, d in ipairs(DATA) do
    for _, e in ipairs(EXT) do
      local f = d .. "/pixmaps/" .. name .. e
      if _c.mtime(f) then return f end
    end
  end
end

function y.icon_path(name, size)
  if not name or name == "" then return nil end
  size = size or 24
  local k = name .. "\0" .. size
  if cache[k] == nil then cache[k] = find_icon(name, size) or false end
  return cache[k] or nil
end

-- ikon SVG satu warna dari <config>/icons/ (atau share/yazna/icons), diwarnai fg.
-- name: "wifi-4", path lengkap, atau fungsi. p.tint = false memakai warna asli file-nya.
local warned = {}
local function svg_path(name)
  if not name or name == "" then return nil end
  if name:find("/", 1, true) then return name end
  if _c.mtime(CONFIG_DIR .. "/icons/" .. name .. ".svg") then return CONFIG_DIR .. "/icons/" .. name .. ".svg" end
  for _, d in ipairs(DATA) do
    local f = d .. "/yazna/icons/" .. name .. ".svg"
    if _c.mtime(f) then return f end
  end
  if not warned[name] then warned[name] = true; io.stderr:write("yazna: ikon '" .. name .. ".svg' tidak ada di folder icons/\n") end
end
function y.svg(name, size, p)
  p = p or {}
  size = size or 18
  p.width, p.height = size, size
  if p.tint == nil then p.tint = true end
  p.src = type(name) == "function" and function() return svg_path(name()) end or svg_path(name)
  return y.image(p)
end

function y.icon(name, size, p)
  p = p or {}
  size = size or 24
  p.width, p.height = size, size
  p.src = type(name) == "function" and function() return y.icon_path(name(), size) end or y.icon_path(name, size)
  return y.image(p)
end

---------------------------------------------------------------- .desktop
local lang = (env("LC_ALL") or env("LC_MESSAGES") or env("LANG", "")):match("^[%a_]+") or ""
local short = lang:match("^%a+")
local DESK = {}
for d in env("XDG_CURRENT_DESKTOP", ""):gmatch("[^:]+") do DESK[d] = true end

local function listed(s) for d in (s or ""):gmatch("[^;]+") do if DESK[d] then return true end end end
local function in_path(cmd)
  if cmd:sub(1, 1) == "/" then return _c.mtime(cmd) end
  for d in env("PATH", "/usr/bin"):gmatch("[^:]+") do if _c.mtime(d .. "/" .. cmd) then return true end end
end

local function parse(path, id)
  local s = _c.read(path)
  local body = s and ("\n" .. s):match("\n%[Desktop Entry%]%s*\n(.*)")
  if not body then return end
  body = "\n" .. (body:match("^(.-)\n%[") or body)
  local v = {}
  for k, x in body:gmatch("\n([%w%-]+[%[%]%w_@%.%-]*)%s*=%s*([^\n\r]*)") do v[k] = x end
  if v.Type ~= "Application" or not v.Exec or v.NoDisplay == "true" or v.Hidden == "true" then return end
  if v.OnlyShowIn and not listed(v.OnlyShowIn) or listed(v.NotShowIn) then return end
  if v.TryExec and not in_path(v.TryExec) then return end
  local function tr(k) return v[k .. "[" .. lang .. "]"] or short and v[k .. "[" .. short .. "]"] or v[k] end
  local name = tr "Name" or id
  return { id = id, name = name, comment = tr "Comment" or tr "GenericName" or "", icon = v.Icon or "", exec = v.Exec, path = v.Path,
    terminal = v.Terminal == "true", file = path, categories = v.Categories or "", wmclass = v.StartupWMClass or "",
    words = (name .. " " .. (v.Name or "") .. " " .. (v.GenericName or "") .. " " .. (v.Keywords or ""):gsub(";", " ") .. " " .. id):lower() }
end

local apps, stamp
local function signature()
  local s = {}
  for i, d in ipairs(DATA) do s[i] = tostring(_c.mtime(d .. "/applications") or 0) end
  return table.concat(s, " ")
end
function y.apps()
  local sig = signature()                     -- folder berubah = ada yang dipasang/dihapus
  if apps and sig == stamp then return apps end
  apps, stamp, cache = {}, sig, {}
  local seen = {}
  local function scan(dir, prefix)
    for _, f in ipairs(_c.list(dir) or {}) do
      if f:match("%.desktop$") then
        local id = prefix .. f:sub(1, -9)
        if not seen[id] then                  -- milik pengguna menang atas milik sistem
          seen[id] = true
          local a = parse(dir .. "/" .. f, id)
          if a then apps[#apps + 1] = a end
        end
      elseif not f:find(".", 1, true) and prefix == "" then scan(dir .. "/" .. f, f .. "-") end
    end
  end
  for _, d in ipairs(DATA) do scan(d .. "/applications", "") end
  table.sort(apps, function(a, b) return a.name:lower() < b.name:lower() end)
  return apps
end

-- Nama ikon untuk sebuah window, dicocokkan lewat file .desktop-nya.
local by_class, by_stamp = {}, nil
local function lookup(class)
  local list = y.apps()
  if by_stamp ~= stamp then by_class, by_stamp = {}, stamp end
  local c = class:lower()
  if by_class[c] == nil then
    local app
    for _, k in ipairs { function(a) return a.wmclass:lower() == c end, function(a) return a.id:lower() == c end,
      function(a) return (a.exec:match("^%S*/([^%s/]+)") or a.exec:match("^%S+") or ""):lower() == c end,
      function(a) return a.id:lower():match("[^%.]+$") == c end } do
      for _, a in ipairs(list) do if k(a) and a.icon ~= "" then app = a; break end end
      if app then break end
    end
    local icon = app and y.icon_path(app.icon, 24) and app.icon or y.icon_path(c, 24) and c or "application-x-executable"
    by_class[c] = { app = app, icon = icon }
  end
  return by_class[c]
end
function y.window_icon(class) return lookup(class).icon end
function y.window_app(class) return lookup(class).app end       -- entri y.apps(), atau nil

---------------------------------------------------------------- jalankan & cari
local USED = env("XDG_STATE_HOME", HOME .. "/.local/state") .. "/yazna/apps"
local used
local function usage()
  if not used then
    used = {}
    for n, id in (_c.read(USED) or ""):gmatch("(%d+) ([^\n]+)") do used[id] = tonumber(n) end
  end
  return used
end

local function quote(s) return "'" .. s:gsub("'", "'\\''") .. "'" end
local function terminal()
  local t = os.getenv("TERMINAL")
  if t and t ~= "" then return t end
  for _, n in ipairs { "alacritty", "kitty", "wezterm", "st", "urxvt", "xfce4-terminal", "konsole", "gnome-terminal", "xterm" } do
    if in_path(n) then return n end
  end
  return "xterm"
end

function y.launch(a)
  local cmd = a.exec:gsub("%%(.)", function(c)
    if c == "%" then return "%" end
    if c == "c" then return quote(a.name) end
    if c == "k" then return quote(a.file) end
    return ""
  end)
  if a.terminal then
    local t = terminal()
    cmd = t .. (t:match("gnome%-terminal") and " -- " or t:match("wezterm") and " start -- " or t:match("xfce4") and " -x " or " -e ") .. cmd
  end
  if a.path and a.path ~= "" then cmd = "cd " .. quote(a.path) .. " && " .. cmd end
  _c.exec(cmd)
  local u, out = usage(), {}
  u[a.id] = (u[a.id] or 0) + 1
  for id, n in pairs(u) do out[#out + 1] = n .. " " .. id end
  _c.write(USED, table.concat(out, "\n") .. "\n")
end

-- skor: awalan nama > awal kata > di tengah nama > kata kunci > huruf berurutan
local function score(a, q)
  local n = a.name:lower()
  local i = n:find(q, 1, true)
  if i == 1 then return 100 - #n * 0.1 end
  if i then return (n:sub(i - 1, i - 1):match("[%w]") and 60 or 80) - #n * 0.1 end
  if a.words:find(q, 1, true) then return 40 end
  local p = 1
  for c in q:gmatch(".") do
    p = n:find(c, p, true)
    if not p then return end
    p = p + 1
  end
  return 20 - #n * 0.1
end

function y.search(q, list)
  q = (q or ""):lower():gsub("^%s+", ""):gsub("%s+$", "")
  local r, u = {}, usage()
  for i, a in ipairs(list or y.apps()) do
    local s = q == "" and 0 or score(a, q)
    if s then r[#r + 1] = { s + math.min(15, (u[a.id] or 0) * (q == "" and 1 or 0.5)), i, a } end
  end
  table.sort(r, function(a, b) if a[1] ~= b[1] then return a[1] > b[1] end return a[2] < b[2] end)
  for i = 1, #r do r[i] = r[i][3] end
  return r
end
