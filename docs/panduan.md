<div align="right"><a href="guide.md">English</a> · <b>Bahasa Indonesia</b></div>

# Membuat widget sendiri

Semua di Yazna dibangun dari empat hal: **node** (box, teks, canvas, ...), **state**, **window**, dan **data source**. Bar, dock, launcher, sampai lock screen cuma kombinasi dari keempatnya.

Cara belajar paling cepat: jalankan `yazna -c examples/galeri.lua`, edit file-nya, simpan, lalu lihat apa yang berubah.

![Galeri widget](images/widgets.png)

## 1. Component cuma function biasa

```lua
-- ~/.config/yazna/widget/button.lua
local y = yazna
return function(label, action)
  return y.row { padding = { 7, 14 }, radius = 8, bg = "#2a2e38", transition = 120,
    hover = { bg = "#3a3f4c" }, on_click = action, y.text { text = label } }
end
```

```lua
-- config.lua
local y = yazna
local button = require "widget.button"
y.panel { height = 32, button("Terminal", function() y.exec("alacritty") end) }
```

File di dalam subfolder juga memicu auto-reload.

## 2. Pilih jenis window

| Mau bikin | Pakai |
|---|---|
| Bar atau dock | `y.panel` |
| Menu, launcher, atau panel yang tertutup saat klik di luar | `y.popup` |
| OSD, notifikasi, atau widget desktop | `y.overlay` (`layer = "below"`, `click_through = true`) |
| Aplikasi kecil yang diatur window manager | `y.window` |
| Lock screen | `y.lock_screen` di `lock.lua` |

## 3. Layout

- `row` dan `column` cukup untuk hampir semuanya. `grow = 1` mengisi sisa ruang.
- `stack` menumpuk child di atas satu sama lain. Atur posisinya dengan `place` (`fill`, `center`, `top-left`, ...) atau bebas dengan `x` dan `y`.
- `grid { columns = 3 }` membuat kolom dengan lebar sama.
- `scroll { max_height = 300 }` untuk konten yang panjang.

## 4. Custom drawing

```lua
y.canvas { width = 120, height = 120, draw = function(c, w, h)
  c:color("#e0a458"):line_width(6):cap("round")
   :arc(w / 2, h / 2, 50, -90, -90 + 360 * y.sys.cpu):stroke()
  c:text(w / 2, h / 2 - 10, ("%d%%"):format(y.sys.cpu * 100), { align = "center", size = 16 })
end }
```

State yang dibaca di dalam `draw` akan di-track, jadi canvas ini hanya digambar ulang saat pemakaian CPU berubah.

Method canvas: `move_to line_to curve_to rect rrect arc circle close new_path` · `fill stroke clip paint` · `color linear radial` · `line_width cap join dash operator` · `translate rotate scale save restore` · `text image`. Sudut dalam derajat.

## 5. Animasi

- `transition = 200` + `easing = "out|in|in-out|linear|back|spring"` memberi animasi saat property berubah, termasuk `rotate scale shift_x shift_y x y`.
- `y.animate { from, to, duration, easing, loop, on = function(v) end }` untuk hal lain, misalnya canvas.

Animasi `loop` terus memakai CPU. Di laptop lama, pakai hanya di popup yang terbuka sebentar.

## 6. Sambungkan ke data source apa pun

| Source | Pakai |
|---|---|
| Command yang jalan sekali | `y.spawn("cmd", fn)` |
| Program yang terus mengeluarkan output | `y.listen("cmd", fn)` |
| Program yang juga perlu dikirimi input | `y.process { cmd, on_line, on_exit }`, lalu `:send(text)` |
| Socket (mpd, bspwm, ...) | `y.socket(path, fn)` |
| File yang berubah | `y.watch(path, fn)` + `y.read(path)` |
| D-Bus | `y.bus.call`, `y.bus.on`, `y.bus.own` |
| i3 | `y.i3.cmd`, `y.i3.on("window", fn)` |
| Internet | `y.spawn("curl -s ...", function(out) y.json.decode(out) end)` |

Simpan hasilnya ke `y.state`, dan semua widget yang membacanya akan update sendiri.

## 7. Icon SVG

```lua
local s = y.state { on = true }
y.svg("wifi-4", 20, { fg = "#ffcc00" })                         -- ~/.config/yazna/icons/wifi-4.svg, diwarnai dengan fg
y.svg(function() return s.on and "volume-high" or "volume-off" end, 20)
y.svg("logo", 24, { tint = false })                             -- pakai warna asli file-nya
```

Taruh file `.svg` apa pun di `icons/`, lalu panggil namanya tanpa ekstensi. Untuk mengganti icon bawaan, tambahkan file dengan nama yang sama.

`y.icon("firefox", 24)` berbeda: itu mengambil icon aplikasi dari icon theme kamu (Tela, Papirus).

## 8. Backend Python

Window, workspace, notifikasi, media, volume, baterai, dan tray sudah built-in, jadi tidak butuh script. Untuk yang lain, print satu JSON object per baris, seperti `deflisten` di Eww.

```python
# ~/.config/yazna/scripts/temp.py
import json, time
while True:
    temp = int(open("/sys/class/thermal/thermal_zone0/temp").read()) // 1000
    print(json.dumps({"temp": temp}), flush=True)      # flush wajib
    time.sleep(5)
```

```lua
local s = y.state { temp = 0 }
y.listen("python3 " .. CONFIG_DIR .. "/scripts/temp.py", function(line)
  local d = y.json.decode(line)
  if d then s.temp = d.temp end
end)
y.text { text = function() return s.temp .. "°C" end }          -- update sendiri
```

- Kalau perlu kirim input juga: `local p = y.process { cmd = "python3 ...", on_line = fn }`, lalu `p:send("hello\n")`. Newline-nya kamu tulis sendiri.
- Script-nya ikut berhenti saat Yazna ditutup atau reload.
- Tiap proses Python memakan sekitar 10 MB, jadi untuk hal kecil lebih hemat ditulis di Lua.

## 9. Hover card dan window preview

```lua
local preview = y.window_preview        -- ambil di awal config, supaya window yang di-minimize tetap punya gambar
local card = y.hover_card { delay = 400, side = "top", build = function(w)
  return y.column { bg = "#16181d", radius = 10, padding = 8, gap = 6, y.text { text = w.title }, preview(w.id, 220, 130) }
end }
-- di widget mana pun:
--   on_enter = function(e) card:enter(e.node, w) end, on_leave = function() card:leave() end
```

Preview butuh compositor (fastcompmgr, picom). Tanpa compositor, `y.window_has_preview(w.id)` bernilai false, jadi tampilkan icon aplikasinya saja.

Contoh lengkapnya ada di [`taskbar.lua`](https://github.com/MDiaznf23/openbox-dynamic/blob/main/.config/yazna/taskbar.lua) milik openbox-dynamic: satu icon per aplikasi, dengan live preview.

### File yang di-drag dari aplikasi lain

`on_drag_over = function(e) end` dan `on_drag_away = function(e) end` dipanggil saat file dari aplikasi lain di-drag di atas widget. Event hover biasa tidak masuk selama drag berlangsung.

Yazna tidak menerima file-nya. Gunanya misalnya untuk memunculkan window tujuan ke depan, seperti yang dilakukan `taskbar.lua`.

## 10. Contoh lengkap: catatan cepat

Tekan `Super+n`, ketik catatan, tekan Enter. Klik sebuah catatan untuk menghapusnya.

```lua
local y = yazna
local saved = y.persist("notes", { list = {} })          -- tetap ada setelah reload dan restart

local popup = y.popup { anchor = "center", build = function()
  local field
  local function add(text)
    if text == "" then return end
    local new = { text }
    for _, x in ipairs(saved.list) do new[#new + 1] = x end
    saved.list = new                                     -- ganti table-nya, jangan ubah isinya
    field:set_text("")
  end
  field = y.input { placeholder = "Ketik catatan, lalu tekan Enter", on_submit = add }
  return y.column { width = 340, bg = "#16181d", radius = 14, padding = 14, gap = 10, field,
    y.scroll { max_height = 260, gap = 4, children = function()
      local rows = {}
      for i, text in ipairs(saved.list) do
        rows[i] = y.row { padding = 8, radius = 8, bg = "#23262e", hover = { bg = "#4a2b2b" }, tooltip = "Klik untuk menghapus",
          on_click = function()
            local rest = {}
            for j, x in ipairs(saved.list) do if j ~= i then rest[#rest + 1] = x end end
            saved.list = rest
          end, y.text { text = text } }
      end
      return rows
    end } }
end }

y.bind("Super+n", function() popup:toggle() end)         -- global hotkey, tanpa mengubah config WM
```

![Popup catatan cepat](images/notes.png)

## 11. Troubleshooting

- Error muncul di terminal tempat Yazna dijalankan, lengkap dengan nomor barisnya.
- `yazna msg stats` menampilkan memory Lua, jumlah node, dan wakeup. Kalau `wakeups` naik cepat padahal tidak ada aktivitas, berarti ada timer atau animasi yang jalan terlalu sering.
- Callback yang jalan lebih dari 3 detik akan dihentikan, supaya popup tidak pernah membuat keyboard freeze.
