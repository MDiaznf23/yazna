-- media.lua — y.media: pemutar musik/video lewat MPRIS.
--   .player .title .artist .album .art (path gambar atau false) .playing
--   .length (detik) .players { name label playing active }
--   .seekable .seek(detik)
--   .toggle() .next() .previous() .select(nama) .position(fn)   fn(detik)
local y, _c = ...
local PRE, OBJ, PL = "org.mpris.MediaPlayer2.", "/org/mpris/MediaPlayer2", "org.mpris.MediaPlayer2.Player"
local EMPTY = { player = false, title = "", artist = "", album = "", art = false, playing = false, length = 0, seekable = false }
local st = y.state(EMPTY)
st.players = {}
local M = setmetatable({}, { __index = st })
y.media = M
local players, by_owner = {}, {}             -- nama -> data;  ":1.42" -> nama

local chosen                                 -- dipilih pengguna lewat select()
local function pick()
  local best = players[chosen]
  if not best then for _, p in pairs(players) do
    if not best or (p.playing and not best.playing) or (p.playing == best.playing and p.seen > best.seen) then best = p end
  end end
  local list = {}
  for n, p in pairs(players) do
    list[#list + 1] = { name = n, label = n:sub(#PRE + 1):gsub("%.instance.*$", ""), playing = p.playing, active = p == best }
  end
  table.sort(list, function(a, b) return a.name < b.name end)
  st.players = list
  for k in pairs(EMPTY) do
    if k == "player" then st.player = best and best.name or false
    else st[k] = best and best[k] or EMPTY[k] end
  end
end

local clock = 0
local function update(name, props)
  local p = players[name]
  if not p then return end
  if props.PlaybackStatus then
    local on = props.PlaybackStatus == "Playing"
    if on ~= p.playing then clock = clock + 1; p.seen = clock end
    p.playing = on
  end
  if props.CanSeek ~= nil then p.seekable = props.CanSeek == true end
  local m = props.Metadata
  if type(m) == "table" then
    local art = m["mpris:artUrl"]
    art = type(art) == "string" and art:match("^file://(.+)")
    art = art and art:gsub("%%(%x%x)", function(x) return string.char(tonumber(x, 16)) end)
    local a = m["xesam:artist"]
    p.title = m["xesam:title"] or ""
    p.artist = type(a) == "table" and table.concat(a, ", ") or a or ""
    p.track = m["mpris:trackid"]
    p.album = m["xesam:album"] or ""
    p.length = (tonumber(m["mpris:length"]) or 0) / 1e6
    p.art = art and _c.mtime(art) and art or false
  end
  pick()
end

local function add(name)
  if players[name] then return end
  clock = clock + 1
  players[name] = { name = name, title = "", artist = "", album = "", art = false, playing = false, length = 0, seen = clock }
  y.bus.call { dest = "org.freedesktop.DBus", path = "/org/freedesktop/DBus", iface = "org.freedesktop.DBus",
    member = "GetNameOwner", sig = "s", args = { name }, reply = function(ok, o) if ok then by_owner[o] = name end end }
  y.bus.call { dest = name, path = OBJ, iface = "org.freedesktop.DBus.Properties", member = "GetAll", sig = "s", args = { PL },
    reply = function(ok, props) if ok then update(name, props) end end }
end

y.bus.on { path = OBJ, iface = "org.freedesktop.DBus.Properties", member = "PropertiesChanged", fn = function() end,
  raw = function(sender, _, iface, props) if iface == PL and by_owner[sender] then update(by_owner[sender], props) end end }
y.bus.on { sender = "org.freedesktop.DBus", iface = "org.freedesktop.DBus", member = "NameOwnerChanged", fn = function(name, old, new)
  if name:sub(1, #PRE) ~= PRE then return end
  if old ~= "" then by_owner[old] = nil; players[name] = nil; pick() end
  if new ~= "" then add(name) end
end }
y.bus.call { dest = "org.freedesktop.DBus", path = "/org/freedesktop/DBus", iface = "org.freedesktop.DBus", member = "ListNames",
  reply = function(ok, names) if ok then for _, n in ipairs(names) do if n:sub(1, #PRE) == PRE then add(n) end end end end }

local function cmd(m)
  return function()
    local p = y.untracked(function() return st.player end)
    if p then y.bus.call { dest = p, path = OBJ, iface = PL, member = m } end
  end
end
function M.seek(sec)
  local p = players[y.untracked(function() return st.player end)]
  if not p then return end
  local us = math.floor(math.max(0, math.min(sec, p.length)) * 1e6)
  if type(p.track) == "string" and p.track:sub(1, 1) == "/" then
    y.bus.call { dest = p.name, path = OBJ, iface = PL, member = "SetPosition", sig = "ox", args = { p.track, us } }
  else                                       -- tanpa trackid hanya bisa geser relatif
    M.position(function(now) y.bus.call { dest = p.name, path = OBJ, iface = PL, member = "Seek", sig = "x", args = { us - math.floor(now * 1e6) } } end)
  end
end
function M.select(name) chosen = name; pick() end
-- Posisi tidak pernah dikirim lewat sinyal (aturan MPRIS), jadi diminta saat perlu.
function M.position(fn)
  local p = y.untracked(function() return st.player end)
  if not p then fn(0) return end
  y.bus.call { dest = p, path = OBJ, iface = "org.freedesktop.DBus.Properties", member = "Get", sig = "ss", args = { PL, "Position" },
    reply = function(ok, us) fn(ok and tonumber(us) and us / 1e6 or 0) end }
end
M.toggle, M.next, M.previous = cmd "PlayPause", cmd "Next", cmd "Previous"
