-- Bar paling sederhana: judul window di kiri, jam di kanan.
local y = yazna

y.panel { edge = "top", height = 28, bg = "#1b1d23", padding = { 0, 12 }, gap = 12,
  y.text { text = function() return y.wm.title end, grow = 1 },
  y.text { text = y.clock("%H:%M:%S"), weight = "bold" },
}
