# Membuat widget sendiri

Semua di Yazna dibangun dari empat hal: **node** (kotak, teks, kanvas, ...), **state**, **window**, dan **sumber data**. Bar, dock, launcher, sampai layar kunci hanyalah kombinasi keempatnya.

Cara belajar tercepat: jalankan `yazna -c examples/galeri.lua`, ubah filenya, simpan, lihat hasilnya.

## 1. Komponen = fungsi biasa

```lua
-- ~/.config/yazna/widget/tombol.lua
local y = yazna
return function(label, aksi)
  return y.row { padding = { 7, 14 }, radius = 8, bg = "#2a2e38", transition = 120,
    hover = { bg = "#3a3f4c" }, on_click = aksi, y.text { text = label } }
end
```

```lua
-- config.lua
local tombol = require "widget.tombol"
y.panel { height = 32, tombol("Terminal", function() y.exec("alacritty") end) }
```

File di subfolder ikut memicu muat ulang otomatis.

## 2. Pilih jenis window

| Mau membuat | Pakai |
|---|---|
| bar, dock | `y.panel` |
| menu, launcher, panel yang tertutup saat klik di luar | `y.popup` |
| OSD, notifikasi, widget desktop | `y.overlay` (`layer = "below"`, `click_through = true`) |
| aplikasi kecil yang dikelola WM | `y.window` |
| layar kunci | `y.lock_screen` di `lock.lua` |

## 3. Tata letak

`row` dan `column` untuk hampir semuanya, `grow = 1` untuk mengisi sisa ruang, `stack` untuk menumpuk. Di dalam `stack`, anak ditempatkan dengan `place` (`fill`, `center`, `top-left`, ...) atau posisi bebas `x` dan `y`. `grid { columns = 3 }` untuk kolom sama lebar, `scroll { max_height = 300 }` untuk isi yang panjang.

## 4. Gambar bebas

```lua
y.canvas { width = 120, height = 120, draw = function(c, w, h)
  c:color("#e0a458"):line_width(6):cap("round")
   :arc(w / 2, h / 2, 50, -90, -90 + 360 * y.sys.cpu):stroke()
  c:text(w / 2, h / 2 - 10, ("%d%%"):format(y.sys.cpu * 100), { align = "center", size = 16 })
end }
```

State yang dibaca di dalam `draw` dilacak: kanvas ini digambar ulang hanya saat CPU berubah.

Metode kanvas: `move_to line_to curve_to rect rrect arc circle close new_path` · `fill stroke clip paint` · `color linear radial` · `line_width cap join dash operator` · `translate rotate scale save restore` · `text image`. Sudut dalam derajat.

## 5. Gerak

- `transition = 200` + `easing = "out|in|in-out|linear|back|spring"` untuk perubahan properti, termasuk `rotate scale shift_x shift_y x y`.
- `y.animate { from, to, duration, easing, loop, on = function(v) end }` untuk hal lain, misalnya kanvas.

Animasi `loop` memakai CPU terus. Di laptop lama, batasi ke popup yang hanya terbuka sebentar.

## 6. Sambungkan ke data apa pun

| Sumber | Pakai |
|---|---|
| perintah sekali jalan | `y.spawn("cmd", fn)` |
| program yang terus menulis | `y.listen("cmd", fn)` |
| program dua arah | `y.process { cmd, on_line, on_exit }` lalu `:send(teks)` |
| socket (mpd, bspwm, ...) | `y.socket(path, fn)` |
| file yang berubah | `y.watch(path, fn)` + `y.read(path)` |
| D-Bus | `y.bus.call`, `y.bus.on`, `y.bus.own` |
| i3 | `y.i3.cmd`, `y.i3.on("window", fn)` |
| internet | `y.spawn("curl -s ...", function(out) y.json.decode(out) end)` |

Simpan hasilnya ke `y.state`, dan widget yang membacanya akan ikut berubah.

## 7. Ikon SVG

```lua
y.svg("wifi-4", 20, { fg = "#ffcc00" })                         -- ~/.config/yazna/icons/wifi-4.svg, diwarnai fg
y.svg(function() return s.nyala and "volume-high" or "volume-off" end, 20)
y.svg("logo", 24, { tint = false })                             -- warna asli dari file
```

Taruh file `.svg` apa pun di `icons/`, lalu panggil namanya tanpa akhiran. Untuk mengganti ikon bawaan, timpa filenya.
`y.icon("firefox", 24)` berbeda: itu ikon aplikasi dari tema ikon (Tela, Papirus).

## 8. Backend dengan Python

Yang sudah bawaan (window, workspace, notifikasi, media, volume, baterai, tray) tidak butuh skrip. Untuk yang lain, cetak satu JSON per baris, seperti `deflisten` di Eww.

```python
# ~/.config/yazna/skrip/suhu.py
import json, time
while True:
    suhu = int(open("/sys/class/thermal/thermal_zone0/temp").read()) // 1000
    print(json.dumps({"suhu": suhu}), flush=True)      # flush wajib
    time.sleep(5)
```

```lua
local s = y.state { suhu = 0 }
y.listen("python3 " .. CONFIG_DIR .. "/skrip/suhu.py", function(baris)
  local d = y.json.decode(baris)
  if d then s.suhu = d.suhu end
end)
y.text { text = function() return s.suhu .. "°C" end }          -- berubah sendiri
```

Dua arah: `local p = y.process { cmd = "python3 ...", on_line = fn }`, lalu `p:send("halo\n")`. Baris baru ditulis sendiri.
Skripnya ikut berhenti saat Yazna berhenti atau memuat ulang. Tiap proses Python memakan sekitar 10 MB, jadi untuk hal kecil lebih hemat menulisnya di Lua.

## 9. Kartu hover dan pratinjau window

```lua
local preview = y.window_preview        -- ambil di awal config, supaya window yang diminimize tetap punya gambar
local kartu = y.hover_card { delay = 400, side = "top", build = function(w)
  return y.column { bg = "#16181d", radius = 10, padding = 8, gap = 6, y.text { text = w.title }, preview(w.id, 220, 130) }
end }
-- di widget mana pun:
--   on_enter = function(e) kartu:enter(e.node, w) end, on_leave = function() kartu:leave() end
```

Pratinjau butuh compositor (fastcompmgr, picom). Tanpa itu `y.window_has_preview(w.id)` bernilai false; tampilkan ikonnya saja.
Contoh lengkap: `taskbar.lua` di config openbox (satu ikon per aplikasi, seperti Windows).

### File yang diseret dari aplikasi lain

`on_drag_over = function(e) end` dan `on_drag_away = function(e) end` dipanggil saat file dari aplikasi lain melewati widget. Event hover biasa tidak datang selama menyeret. File-nya sendiri tidak diterima Yazna; gunanya misalnya memunculkan window tujuan, seperti di `taskbar.lua`.

## 10. Contoh utuh: catatan cepat

```lua
local y = yazna
local simpan = y.persist("catatan", { daftar = {} })     -- selamat dari reload dan restart

local popup = y.popup { anchor = "center", build = function()
  local kolom
  local function tambah(t)
    if t == "" then return end
    local baru = { t }
    for _, x in ipairs(simpan.daftar) do baru[#baru + 1] = x end
    simpan.daftar = baru                                 -- ganti tabelnya, jangan ubah isinya
    kolom:set_text("")
  end
  kolom = y.input { placeholder = "Tulis lalu Enter", on_submit = tambah }
  return y.column { width = 340, bg = "#16181d", radius = 14, padding = 14, gap = 10, kolom,
    y.scroll { max_height = 260, gap = 4, children = function()
      local r = {}
      for i, t in ipairs(simpan.daftar) do
        r[i] = y.row { padding = 8, radius = 8, bg = "#23262e", hover = { bg = "#4a2b2b" }, tooltip = "Klik untuk menghapus",
          on_click = function()
            local s = {}
            for j, x in ipairs(simpan.daftar) do if j ~= i then s[#s + 1] = x end end
            simpan.daftar = s
          end, y.text { text = t } }
      end
      return r
    end } }
end }

y.bind("Super+n", function() popup:toggle() end)         -- tombol global, tanpa menyentuh config WM
```

## 11. Kalau ada yang aneh

- Error muncul di terminal tempat Yazna dijalankan, lengkap dengan nomor baris.
- `yazna msg stats` menampilkan memori Lua, jumlah node, dan jumlah bangun. `wakeups` yang naik cepat saat diam berarti ada timer atau animasi yang terlalu sering.
- Callback yang berjalan lebih dari 3 detik dihentikan, supaya popup tidak membekukan keyboard.
