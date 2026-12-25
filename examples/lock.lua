-- lock.lua — tampilan layar kunci. Simpan ke ~/.config/yazna/lock.lua
--   yazna lock               kunci sungguhan
--   yazna -c lock.lua        pratinjau di window biasa, tidak mengunci
local y = yazna
local L = y.lock             -- length, status ("idle" | "checking" | "wrong"), fails, caps

local MSG = { idle = "", checking = "Memeriksa…", wrong = "Password salah" }

y.lock_screen { build = function(m)
  return y.stack { bg = "#14161b",
    y.image { src = "screenshot" },        -- desktop yang diblur; ganti dengan "/path/gambar.jpg" + fit = "cover"
    y.box { bg = "#0d0f1399" },
    y.column { place = "center", gap = 4, align = "center",
      y.text { text = y.clock("%H:%M"), size = 92, weight = 300 },
      y.text { text = y.clock("%A, %d %B"), size = 17, fg = "#ffffffb0" },
      y.box { height = 46 },
      y.row { height = 46, width = 250, radius = 23, justify = "center", gap = 7, transition = 160,
        bg = function() return L.status == "wrong" and "#7a2e2e" or "#ffffff1c" end,
        border = function() return L.status == "checking" and "#e0a458" or "#ffffff24" end,
        children = function()
          if L.length == 0 then return { y.text { text = "Ketik password", fg = "#ffffff80" } } end
          local r = {}
          for i = 1, math.min(L.length, 18) do r[i] = y.box { width = 8, height = 8, radius = 4, bg = "#ffffff" } end
          return r
        end },
      y.box { height = 6 },
      y.text { size = 12, fg = "#ffffffa0", text = function()
        local s = L.caps and "Caps Lock menyala" or MSG[L.status]
        return s ~= "" and s or L.fails > 0 and L.fails .. " kali gagal" or " "
      end },
    },
  }
end }
