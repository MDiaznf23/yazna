-- preview.lua — isi window sebagai gambar kecil (butuh compositor, misalnya fastcompmgr atau picom).
--   local preview = y.window_preview       ambil di awal config: sejak saat itu gambar terakhir
--                                          window yang diminimize ikut diingat
--   preview(w.id, 220, 130)                widget gambar, menyegarkan diri selama terlihat
--   y.window_has_preview(w.id)             false = belum pernah terlihat; pakai ikon saja
local y, _c = ...
_c.preview_start()
y.window_has_preview = _c.preview_has
function y.window_preview(id, width, height, p)
  p = p or {}
  p.width, p.height = width or 220, height or 130
  local live = p.live
  p.live = nil
  local n = y.image(p)
  _c.set(n.id, "preview", id)
  if live ~= false then y.every(live or 0.4, function() _c.set(n.id, "preview", id) end) end
  return n
end
