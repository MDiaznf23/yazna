-- notify.lua — y.notifications: server org.freedesktop.Notifications.
--   .popups   daftar yang sedang tampil (terbaru dulu)
--   .history  yang sudah lewat, maksimal 50
--   .dnd      true = jangan tampilkan (yang critical tetap tampil)
--   .timeout  detik per urgensi, { [0] = low, [1] = normal, [2] = critical }; 0 = tidak hilang
--   :dismiss(id) :invoke(id, "default") :clear()
--   :hold(id, true) menahan hitung mundurnya (misalnya selama pointer di atasnya), :hold(id, false) melanjutkan
-- .duration tiap notifikasi: lama tampilnya dalam detik, atau false bila tidak hilang sendiri
local y, _c, _, savers = ...
local PATH, IFACE = "/org/freedesktop/Notifications", "org.freedesktop.Notifications"
-- riwayat & mode jangan ganggu bertahan saat reload (di memori, tidak ditulis ke disk)
local keep = y.persist("notifications", { history = {}, dnd = false }, { disk = false })
local live = y.state { popups = {}, active = false, timeout = { [0] = 6, [1] = 6, [2] = 0 } }
local st = setmetatable({}, {
  __index = function(_, k) if k == "history" or k == "dnd" then return keep[k] end return live[k] end,
  __newindex = function(_, k, v) if k == "history" or k == "dnd" then keep[k] = v else live[k] = v end end,
})
local N = setmetatable({}, { __index = st, __newindex = st })
y.notifications = N
local items, timers, left, serial = {}, {}, {}, 0      -- items: id -> data
for _, it in ipairs(keep.history) do serial = math.max(serial, it.id) end      -- id tetap unik setelah reload

local ENT = { amp = "&", lt = "<", gt = ">", quot = '"', apos = "'" }
local function plain(s)
  return (s:gsub("<[bB][rR]%s*/?>", "\n"):gsub("</?%a[^>]*>", "")
    :gsub("&#(%d+);", function(n) n = tonumber(n); return n < 128 and string.char(n) or "" end)
    :gsub("&(%a+);", ENT))
end

local function without(list, id)
  local r = {}
  for _, it in ipairs(list) do if it.id ~= id then r[#r + 1] = it end end
  return r
end

-- alasan: 1 habis waktu, 2 ditutup pengguna, 3 ditutup aplikasinya
local function close(id, reason)
  local it = items[id]
  if not it then return end
  items[id] = nil
  left[id] = nil
  if timers[id] then _c.cancel(timers[id]); timers[id] = nil end
  y.untracked(function()
    st.popups = without(st.popups, id)
    if not it.transient then
      local h = { {} }
      for k, v in pairs(it) do h[1][k] = v end
      h[1].pixels = false                    -- riwayat tidak menyimpan gambar mentah
      for i, x in ipairs(st.history) do if i < 50 then h[#h + 1] = x end end
      st.history = h
    end
  end)
  y.bus.emit { path = PATH, iface = IFACE, member = "NotificationClosed", sig = "uu", args = { id, reason } }
end

-- yang masih tampil saat config dimuat ulang dipindah ke riwayat, bukan hilang
table.insert(savers, 1, function()
  y.untracked(function()
    local h = {}
    for _, it in ipairs(live.popups) do
      if not it.transient then
        local c = {}
        for k, v in pairs(it) do c[k] = v end
        c.pixels = false
        h[#h + 1] = c
      end
    end
    if #h == 0 then return end
    for i, x in ipairs(keep.history) do if i < 50 then h[#h + 1] = x end end
    keep.history = h
  end)
end)

-- left[id] = { sisa dalam ms, mulai dihitung sejak }
local function count(id, ms)
  left[id] = { ms, y.read("/proc/uptime"):match("^%S+") * 1000 }
  timers[id] = _c.timer(ms, function() timers[id] = nil; close(id, 1) end)
end
function N:hold(id, on)
  local l = left[id]
  if not l or not items[id] or (on == (timers[id] == nil)) then return end
  if on then
    _c.cancel(timers[id]); timers[id] = nil
    l[1] = l[1] - (y.read("/proc/uptime"):match("^%S+") * 1000 - l[2])
  else count(id, math.max(1000, l[1])) end
end
function N:dismiss(id) close(id, 2) end
function N:invoke(id, key)
  if not items[id] then return end
  y.bus.emit { path = PATH, iface = IFACE, member = "ActionInvoked", sig = "us", args = { id, key or "default" } }
  close(id, 2)
end
function N:clear()
  for _, it in ipairs(y.untracked(function() return st.popups end)) do close(it.id, 2) end
  st.history = {}
end

local function pixels(h)
  local d = h["image-data"] or h["image_data"] or h["icon_data"]
  if type(d) ~= "table" or type(d[7]) ~= "string" or d[5] ~= 8 then return false end
  return { width = d[1], height = d[2], stride = d[3], channels = d[6], data = d[7] }
end
local function icon(s)
  if not s or s == "" then return false end
  s = s:gsub("^file://", ""):gsub("%%(%x%x)", function(x) return string.char(tonumber(x, 16)) end)
  if s:sub(1, 1) == "/" then return _c.mtime(s) and s or false end
  return y.icon_path(s, 48) or false
end

local function notify(_, app, replaces, app_icon, summary, body, acts, hints, timeout)
  local id = replaces
  if id == 0 or not items[id] then
    serial = serial + 1
    id = serial
  end
  local actions, default = {}, false
  for i = 1, #acts, 2 do
    if acts[i] == "default" then default = true else actions[#actions + 1] = { key = acts[i], label = acts[i + 1] or acts[i] } end
  end
  local px = pixels(hints)
  local it = { id = id, app = app, summary = plain(summary), body = plain(body), urgency = hints.urgency or 1,
    pixels = px, icon = not px and (icon(hints["image-path"] or hints["image_path"]) or icon(app_icon)) or false,
    actions = actions, default = default, transient = hints.transient or false, time = os.time(),
    value = hints.value and hints.value / 100 or false }
  local ms = timeout > 0 and timeout or timeout < 0 and (y.untracked(function() return st.timeout end)[it.urgency] or 6) * 1000 or 0
  it.duration = ms > 0 and ms / 1000 or false
  local old = items[id]
  items[id] = it
  y.untracked(function()
    if st.dnd and it.urgency < 2 then close(id, 1); return end
    local list = {}
    if old then
      for i, x in ipairs(st.popups) do list[i] = x.id == id and it or x end
    else
      list[1] = it
      for _, x in ipairs(st.popups) do list[#list + 1] = x end
    end
    st.popups = list
    if timers[id] then _c.cancel(timers[id]); timers[id] = nil end
    left[id] = nil
    if ms > 0 then count(id, ms) end
  end)
  return "u", { id }
end

st.active = y.bus.own("org.freedesktop.Notifications", { [PATH] = { [IFACE] = {
  Notify = notify,
  CloseNotification = function(_, id) close(id, 3) end,
  GetCapabilities = function() return "as", { { "body", "actions", "icon-static", "persistence" } } end,
  GetServerInformation = function() return "ssss", { "yazna", "yazna", "0.4", "1.2" } end,
} } })
if not st.active then
  io.stderr:write("yazna: notifikasi dipegang program lain (dunst?), atau D-Bus session tidak ada\n")
end
