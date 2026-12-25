-- dbus.lua — y.bus: panggil metode, dengarkan sinyal, sediakan objek.
local y, _c = ...
local B = {}
y.bus = B
local listeners, objects = {}, {}

-- B.call { bus="system", dest=, path=, iface=, member=, sig="su", args={...}, reply=function(ok, ...) end }
-- Nilai bertipe variant ditulis { "tanda", nilai }. Hasil variant sudah dibuka.
function B.call(o)
  return _c.bus_call(o.bus or "session", o.dest, o.path, o.iface, o.member, o.sig or "", o.args or {}, o.reply)
end

-- B.on { bus=, sender=, path=, iface=, member=, fn=function(...) end }
function B.on(o)
  local r = "type='signal'"
  for k, key in pairs { sender = "sender", path = "path", iface = "interface", member = "member" } do
    if o[k] then r = r .. "," .. key .. "='" .. o[k] .. "'" end
  end
  _c.bus_match(o.bus or "session", r)
  listeners[#listeners + 1] = o
end

function B.emit(o) _c.bus_emit(o.bus or "session", o.path, o.iface, o.member, o.sig or "", o.args or {}) end

-- B.own("nama.bus", { ["/path"] = { ["iface"] = { Metode = function(sender, ...) return "tanda", {hasil} end } } })
function B.own(name, tree, bus)
  if not _c.bus_name(bus or "session", name) then return false end
  for p, t in pairs(tree) do objects[p] = t end
  return true
end

_c.bus_hook(function(bus, kind, sender, path, iface, member, ...)
  if kind == "call" then
    local f = objects[path] and objects[path][iface] and objects[path][iface][member]
    if f then
      local sig, args = f(sender, ...)
      return sig or "", args or {}
    end
    return
  end
  for i = 1, #listeners do
    local l = listeners[i]
    if (l.bus or "session") == bus and (not l.path or l.path == path) and (not l.iface or l.iface == iface)
      and (not l.member or l.member == member) and (not l.sender or l.sender:sub(1, 1) ~= ":" or l.sender == sender) then
      local ok, err = xpcall(l.fn, debug.traceback, ...)
      if not ok then io.stderr:write("yazna: lua: ", tostring(err), "\n") end
      if l.raw then l.raw(sender, path, ...) end
    end
  end
end)
