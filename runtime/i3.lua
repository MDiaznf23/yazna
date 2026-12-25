-- i3.lua — y.i3: yang tidak ada di EWMH. Untuk i3 (dan sway).
--   .connected .mode .workspaces { name num output focused visible urgent }
--   .cmd("workspace 3", fn)   .on("window", function(event) end)
local y, _c = ...
local st = y.state { connected = false, mode = "default", workspaces = {} }
local I = setmetatable({}, { __index = st })
y.i3 = I
local TYPE = { run_command = 0, get_workspaces = 1, subscribe = 2 }
local EVENT = { [0] = "workspace", "output", "mode", "window", "barconfig_update", "binding", "shutdown", "tick" }
local sock, buf, waiting = nil, "", {}        -- balasan i3 datang sesuai urutan permintaan
local handlers, subscribed = {}, { workspace = true, mode = true, output = true }

local function u32(n) return string.char(n % 256, math.floor(n / 256) % 256, math.floor(n / 65536) % 256, math.floor(n / 16777216) % 256) end
local function rd(s, i) local a, b, c, d = s:byte(i, i + 3); return a + b * 256 + c * 65536 + d * 16777216, d end
local function send(kind, payload, fn)
  if not sock then return false end
  waiting[#waiting + 1] = fn or false
  return sock:send("i3-ipc" .. u32(#payload) .. u32(TYPE[kind]) .. payload)
end
local function refresh()
  send("get_workspaces", "", function(list) st.workspaces = list or {} end)
end

local function message(kind, event, body)
  local v = y.json.decode(body)
  if not event then
    local fn = table.remove(waiting, 1)
    if fn then fn(v) end
    return
  end
  local name = EVENT[kind]
  if name == "mode" and v then st.mode = v.change
  elseif name == "workspace" or name == "output" then refresh() end
  for _, fn in ipairs(handlers[name] or {}) do fn(v or {}) end
end

local connect
local function data(chunk)
  if not chunk then                           -- i3 di-restart: soketnya diganti
    sock, buf, waiting, st.connected = nil, "", {}, false
    _c.timer(1000, connect)
    return
  end
  buf = buf .. chunk
  while #buf >= 14 do
    local len = rd(buf, 7)
    if #buf < 14 + len then break end
    local kind, top = rd(buf, 11)
    local body = buf:sub(15, 14 + len)
    buf = buf:sub(15 + len)
    message(top >= 128 and kind - 2147483648 or kind, top >= 128, body)
  end
end
local function subscribe(names) send("subscribe", y.json.encode(names)) end
function connect()
  local path = _c.root_prop("I3_SOCKET_PATH") or os.getenv("SWAYSOCK")
  if not path then return end
  sock = y.socket(path, data)
  if not sock then _c.timer(3000, connect); return end
  st.connected, st.mode = true, "default"
  local names = {}
  for n in pairs(subscribed) do names[#names + 1] = n end
  subscribe(names)
  refresh()
end

function I.cmd(c, fn) return send("run_command", c, fn) end
function I.on(event, fn)
  handlers[event] = handlers[event] or {}
  table.insert(handlers[event], fn)
  if not subscribed[event] then subscribed[event] = true; subscribe { event } end
end
connect()
