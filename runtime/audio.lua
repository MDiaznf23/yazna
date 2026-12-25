-- audio.lua — y.audio (pactl: PulseAudio & PipeWire) dan y.backlight (sysfs + logind).
--   y.audio.volume .muted   :set(0..1) :change(0.05) :toggle_mute()
--   y.backlight.level       :set(0..1) :change(0.05)      level nil = tidak ada layar yang bisa diatur
local y, _c = ...
local PA = "export LC_ALL=C; "

-- Selama satu perintah berjalan, permintaan berikutnya hanya menyimpan nilai
-- terakhir. Menggeser slider cepat tidak menumpuk puluhan proses.
local function latest(run)
  local busy, want
  local function go(v)
    busy = true
    run(v, function()
      busy = false
      if want ~= nil then local w = want; want = nil; go(w) end
    end)
  end
  return function(v) if busy then want = v else go(v) end end
end
local function clamp(v) return v < 0 and 0 or v > 1 and 1 or v end

local a = y.state { volume = 0, muted = false }
local A = setmetatable({}, { __index = a })
y.audio = A
local changing = 0                            -- abaikan laporan server selama nilai baru dikirim
local refresh = latest(function(_, done)
  _c.spawn(PA .. "pactl get-sink-volume @DEFAULT_SINK@ 2>/dev/null; pactl get-sink-mute @DEFAULT_SINK@ 2>/dev/null", function(out)
    local v = tonumber(out:match("(%d+)%%"))
    if v and changing == 0 then a.volume = v / 100 end
    a.muted = out:match("Mute: yes") ~= nil
    done()
  end)
end)
local send = latest(function(v, done)
  changing = changing + 1
  _c.spawn(PA .. ("pactl set-sink-volume @DEFAULT_SINK@ %d%% 2>/dev/null"):format(v * 100 + 0.5), function()
    changing = changing - 1
    done()
  end)
end)
function A:set(v) v = clamp(v); a.volume = v; send(v) end
function A:change(d) A:set(y.untracked(function() return a.volume end) + d) end
function A:toggle_mute()
  a.muted = not y.untracked(function() return a.muted end)
  _c.spawn(PA .. "pactl set-sink-mute @DEFAULT_SINK@ toggle 2>/dev/null", function() refresh(true) end)
end
refresh(true)
_c.spawn(PA .. [[command -v pactl >/dev/null || exit
while :; do pactl subscribe 2>/dev/null; sleep 5; echo "'change' on server"; done]], function(l)
  if l:find(" on sink #", 1, true) or l:find("on server", 1, true) then refresh(true) end
end, true)

local b = y.state {}
local L = setmetatable({}, { __index = b })
y.backlight = L
local DIR = "/sys/class/backlight/"
local dev = (_c.list(DIR) or {})[1]
local max = dev and tonumber(_c.read(DIR .. dev .. "/max_brightness") or "")
local function read()
  local v = max and tonumber(_c.read(DIR .. dev .. "/brightness") or "")
  if v then b.level = v / max end
end
local put = latest(function(v, done)
  -- logind mengizinkan pengguna sesi aktif mengatur layar tanpa root
  local raw = math.max(1, math.floor(v * max + 0.5))
  local ok = y.bus.call { bus = "system", dest = "org.freedesktop.login1", path = "/org/freedesktop/login1/session/auto",
    iface = "org.freedesktop.login1.Session", member = "SetBrightness", sig = "ssu", args = { "backlight", dev, raw },
    reply = function(sent)
      if sent then done() else _c.spawn("brightnessctl -q s " .. raw .. " 2>/dev/null", done) end
    end }
  if not ok then _c.spawn("brightnessctl -q s " .. raw .. " 2>/dev/null", done) end
end)
function L:set(v)
  if not max then return end
  v = math.max(0.01, clamp(v))                -- jangan sampai layar gelap total
  b.level = v
  put(v)
end
function L:change(d) L:set((y.untracked(function() return b.level end) or 0) + d) end
if max then read(); _c.timer(5000, read, true, true) end
