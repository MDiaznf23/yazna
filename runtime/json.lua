-- json.lua — y.json.decode(teks) dan y.json.encode(nilai). null dibaca sebagai nil.
local y = ...
local J = {}
y.json = J
local ESC = { b = "\b", f = "\f", n = "\n", r = "\r", t = "\t", ['"'] = '"', ["\\"] = "\\", ["/"] = "/" }

local function utf8(n)
  if n < 0x80 then return string.char(n) end
  if n < 0x800 then return string.char(0xc0 + math.floor(n / 64), 0x80 + n % 64) end
  if n < 0x10000 then return string.char(0xe0 + math.floor(n / 4096), 0x80 + math.floor(n / 64) % 64, 0x80 + n % 64) end
  return string.char(0xf0 + math.floor(n / 262144), 0x80 + math.floor(n / 4096) % 64, 0x80 + math.floor(n / 64) % 64, 0x80 + n % 64)
end

local value
local function fail(s, i, m) error(("JSON: %s di posisi %d"):format(m, i), 0) end
local function skip(s, i) return s:find("[^ \t\r\n]", i) or #s + 1 end

local function str(s, i)
  local parts, n = {}, 0
  while true do
    local j = s:find('["\\]', i) or fail(s, i, "string tidak ditutup")
    n = n + 1; parts[n] = s:sub(i, j - 1)
    if s:byte(j) == 34 then return table.concat(parts), j + 1 end
    local c = s:sub(j + 1, j + 1)
    if c == "u" then
      local h = tonumber(s:sub(j + 2, j + 5), 16) or fail(s, j, "\\u tidak sah")
      i = j + 6
      if h >= 0xd800 and h < 0xdc00 and s:sub(i, i + 1) == "\\u" then
        local l = tonumber(s:sub(i + 2, i + 5), 16) or 0
        if l >= 0xdc00 and l < 0xe000 then h = 0x10000 + (h - 0xd800) * 1024 + l - 0xdc00; i = i + 6 end
      end
      n = n + 1; parts[n] = utf8(h)
    else
      n = n + 1; parts[n] = ESC[c] or fail(s, j, "escape tidak sah")
      i = j + 2
    end
  end
end

function value(s, i, depth)
  if depth > 200 then fail(s, i, "terlalu dalam") end
  i = skip(s, i)
  local c = s:sub(i, i)
  if c == '"' then return str(s, i + 1) end
  if c == "{" then
    local t = {}
    i = skip(s, i + 1)
    if s:sub(i, i) == "}" then return t, i + 1 end
    while true do
      if s:sub(i, i) ~= '"' then fail(s, i, "kunci diharapkan") end
      local k, v
      k, i = str(s, i + 1)
      i = skip(s, i)
      if s:sub(i, i) ~= ":" then fail(s, i, "':' diharapkan") end
      v, i = value(s, i + 1, depth + 1)
      t[k] = v
      i = skip(s, i)
      c = s:sub(i, i)
      if c == "}" then return t, i + 1 end
      if c ~= "," then fail(s, i, "',' atau '}' diharapkan") end
      i = skip(s, i + 1)
    end
  end
  if c == "[" then
    local t, n = {}, 0
    i = skip(s, i + 1)
    if s:sub(i, i) == "]" then return t, i + 1 end
    while true do
      n = n + 1
      t[n], i = value(s, i, depth + 1)
      i = skip(s, i)
      c = s:sub(i, i)
      if c == "]" then return t, i + 1 end
      if c ~= "," then fail(s, i, "',' atau ']' diharapkan") end
      i = i + 1
    end
  end
  if s:sub(i, i + 3) == "true" then return true, i + 4 end
  if s:sub(i, i + 4) == "false" then return false, i + 5 end
  if s:sub(i, i + 3) == "null" then return nil, i + 4 end
  local num = s:match("^-?%d+%.?%d*[eE]?[+-]?%d*", i)
  if not num or not tonumber(num) then fail(s, i, "nilai tidak dikenal") end
  return tonumber(num), i + #num
end

-- mengembalikan nil, pesan bila teksnya tidak sah
function J.decode(s)
  local ok, v, i = pcall(value, s, 1, 0)
  if not ok then return nil, v end
  if skip(s, i) <= #s then return nil, "JSON: ada sisa teks di posisi " .. i end
  return v
end

local OUT = { ['"'] = '\\"', ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }
local function quote(s)
  return '"' .. s:gsub('[%z\1-\31"\\]', function(c) return OUT[c] or ("\\u%04x"):format(c:byte()) end) .. '"'
end
local function enc(v, depth)
  local t = type(v)
  if t == "string" then return quote(v) end
  if t == "number" then
    if v ~= v or v == math.huge or v == -math.huge then return "null" end
    return v % 1 == 0 and math.abs(v) < 2 ^ 53 and ("%d"):format(v) or ("%.14g"):format(v)
  end
  if t == "boolean" then return tostring(v) end
  if t == "nil" then return "null" end
  if t ~= "table" then error("JSON: tidak bisa menulis " .. t) end
  if depth > 200 then error("JSON: terlalu dalam (tabel melingkar?)") end
  local r = {}
  if #v > 0 or next(v) == nil then
    for i = 1, #v do r[i] = enc(v[i], depth + 1) end
    return "[" .. table.concat(r, ",") .. "]"
  end
  for k, x in pairs(v) do r[#r + 1] = quote(tostring(k)) .. ":" .. enc(x, depth + 1) end
  table.sort(r)
  return "{" .. table.concat(r, ",") .. "}"
end
function J.encode(v) return enc(v, 0) end
