-- dock.lua — dock dengan daftar window. Muat dari config.lua dengan:  require "dock"
local y = yazna
local wm = y.wm

y.panel { edge = "bottom", height = 52, margin = { 0, 0, 8, 0 }, reserve = 0, dir = "stack",
  y.row { place = "center", bg = "#16181dee", radius = 14, border = "#ffffff14", padding = { 6, 8 }, gap = 6,
    visible = function() return #wm.windows > 0 end,
    each = { key = "id", items = function() return wm.windows end, build = function(w)
      return y.stack { width = 42, height = 42, radius = 10, transition = 150, bg = "#00000000", hover = { bg = "#ffffff14" },
        tooltip = function() return w.title end,
        on_click = function(e)
          if e.button == 2 then wm.close(w.id) elseif w.focused then wm.minimize(w.id) else wm.focus(w.id) end
        end,
        y.icon(function()
          local c = w.class:lower()
          return y.icon_path(c, 28) and c or "application-x-executable"
        end, 28, { place = "center", scale = 1, transition = 150, easing = "back" }),
        y.box { place = "bottom", height = 3, radius = 2, transition = 150, width = function() return w.focused and 18 or 5 end,
          bg = function() return w.urgent and "#e76f51" or w.focused and "#e0a458" or "#ffffff40" end },
      }
    end },
  },
}
