<div align="right"><a href="README.md">English</a> · <b>Bahasa Indonesia</b></div>

# Yazna

Framework UI desktop untuk X11 (i3, openbox, dan window manager lain yang mendukung EWMH). Core-nya ditulis dalam C, UI-nya ditulis dalam Lua.

![Desktop yang dibuat dengan Yazna](docs/images/desktop.webp)

<div align="center"><sub>Bar, control center, dan semua panel lain di sini digambar oleh Yazna. Config: <a href="https://github.com/MDiaznf23/openbox-dynamic">openbox-dynamic</a></sub></div>

## Contoh kodenya

Ini satu `config.lua` yang lengkap:

```lua
local y = yazna
y.panel { edge = "top", height = 28, bg = "#1b1d23", padding = { 0, 12 }, gap = 12,
  y.text { text = function() return y.wm.title end, grow = 1 },
  y.text { text = y.clock("%H:%M") },
}
```

Dan ini hasilnya, judul window di kiri dan jam di kanan:

![Bar dari kode di atas](docs/images/first-bar.png)

Kalau sebuah property diisi **function**, nilainya otomatis update setiap state yang dibacanya berubah.

Mau bikin widget sendiri? Mulai dari [panduan widget](docs/panduan.md).

## Instalasi

**Arch Linux (AUR)**

```sh
yay -S yazna
mkdir -p ~/.config/yazna && cp /usr/share/yazna/{config,lock,dock}.lua ~/.config/yazna/
yazna
```

**Dari source**

```sh
# Debian / Ubuntu / Mint
sudo apt install build-essential pkg-config libluajit-5.1-dev libpango1.0-dev libcairo2-dev \
  libxcb1-dev libxcb-randr0-dev libxcb-shape0-dev libxcb-xfixes0-dev libxcb-composite0-dev \
  libxcb-damage0-dev libxcb-xkb-dev libxcb-xtest0-dev libxkbcommon-x11-dev libdbus-1-dev libjpeg-dev \
  libxcb-screensaver0-dev libpam0g-dev
sudo apt install librsvg2-2 papirus-icon-theme pulseaudio-utils     # opsional: icon SVG, volume
# Arch
sudo pacman -S --needed base-devel luajit pango cairo libxcb libxkbcommon-x11 dbus libjpeg-turbo pam
sudo pacman -S --needed librsvg papirus-icon-theme libpulse     # opsional: icon SVG, volume

make
sudo make install
mkdir -p ~/.config/yazna && cp examples/{config,lock,dock}.lua ~/.config/yazna/
yazna
```

Simpan `config.lua`, dan Yazna akan reload sendiri. Kalau config-nya error, UI yang lama tetap jalan dan pesan error-nya muncul di stderr.

### i3

Di `~/.config/i3/config`, hapus blok `bar { }`, lalu tambahkan:

```
exec --no-startup-id yazna
bindsym $mod+d exec --no-startup-id yazna msg launcher
bindsym $mod+Escape exec --no-startup-id yazna lock
bindsym $mod+Shift+p exec --no-startup-id yazna msg power
bindsym XF86AudioRaiseVolume exec --no-startup-id yazna msg volume +5
bindsym XF86AudioLowerVolume exec --no-startup-id yazna msg volume -5
bindsym XF86AudioMute        exec --no-startup-id yazna msg volume mute
bindsym XF86MonBrightnessUp   exec --no-startup-id yazna msg brightness +5
bindsym XF86MonBrightnessDown exec --no-startup-id yazna msg brightness -5
```

Blok `bar { }` harus dihapus karena system tray hanya bisa dipegang satu program. Notifikasi juga begitu, jadi matikan `dunst` kalau kamu memakainya. Kalau salah satunya masih dipegang program lain, Yazna akan memberi tahu lewat stderr.

### openbox

Tambahkan `yazna &` ke `~/.config/openbox/autostart`, dan di `rc.xml`:

```xml
<keybind key="W-d"><action name="Execute"><command>yazna msg launcher</command></action></keybind>
<keybind key="XF86AudioRaiseVolume"><action name="Execute"><command>yazna msg volume +5</command></action></keybind>
```

## Contoh

| File | Isi |
|---|---|
| `examples/config.lua` | Desktop shell lengkap: bar, launcher, notifikasi, media, power menu |
| `examples/galeri.lua` | Semua widget dasar dalam satu window |
| `examples/dock.lua` | Dock dengan daftar window, load dengan `require "dock"` |
| `examples/lock.lua` | Lock screen |
| `examples/minimal.lua` | Bar tiga baris |

`yazna -c examples/galeri.lua`:

![Galeri widget](docs/images/widgets.png)

## Lock screen

`yazna lock` mengunci session dengan password login kamu lewat PAM. `yazna -c lock.lua` menampilkan preview tanpa mengunci.

- Command-nya baru selesai setelah layar terkunci, jadi `yazna lock && systemctl suspend` aman.
- Untuk auto-lock setelah idle 10 menit, tambahkan ini di config: `y.on_idle(600, function() y.lock_now() end)`.
- Kalau `lock.lua` error atau hang, tampilannya diganti layar polos dan session tetap terkunci.
- Kalau proses lock-nya mati, watchdog akan menjalankannya lagi. Selama jeda itu (kurang dari sedetik) layar terbuka. Ini keterbatasan X11.
- **Saat pertama kali mencoba, siapkan TTY lain** (`Ctrl+Alt+F2`, lalu login). Kalau password kamu ditolak, jalankan `pkill -9 -f "yazna lock"`, sekali untuk semua prosesnya.
- Arch memakai `pam_faillock`: salah password tiga kali akan mengunci akun selama 10 menit, sama seperti di layar login.

## Command line

`yazna [-c file]` · `yazna lock [-c file]` · `yazna msg <nama> [arg...]` · `yazna --version`

Message bawaan: `reload`, `quit`, `stats`.

## API

### Widget

| Function | Keterangan |
|---|---|
| `row`, `column`, `stack` | Container: horizontal, vertikal, bertumpuk |
| `text { text = "..." }` | Teks. Dipotong dengan `…` kalau ruangnya kurang, pakai `wrap = true` + `width` untuk multi-line |
| `image { src = "x.png", width = 24 }` | PNG, JPEG, atau SVG, di-scale ke ukuran tampilnya |
| `icon("firefox", 24)` | Icon dari icon theme (`y.config { icon_theme = "Papirus-Dark" }` untuk menentukan theme-nya) |
| `slider { value = fn, on_change = fn }` | Bisa di-drag dan di-scroll. Di dalam `scroll`, roda mouse menggulir halamannya. `on_done(v)` dipanggil saat dilepas |
| `input { placeholder = "...", on_change = fn, on_submit = fn }` | Text field, hanya bisa di dalam popup. `password = true` untuk menyembunyikan teks |
| `tray { size = 18, gap = 8 }` | System tray, cukup satu. Jumlah icon: `y.wm.tray` |
| `bar`, `arc` | Progress. `value` 0..1, `fg` warna isi, `bg` warna track, `thickness` untuk arc |
| `graph { points = 60 }` | Grafik. `node:set("push", 0.4)` menambah satu titik |
| `canvas { draw = fn }` | Custom drawing, lihat [panduan](docs/panduan.md#4-custom-drawing) |
| `scroll { max_height = 300 }`, `grid { columns = 3 }` | Konten yang bisa di-scroll, kolom dengan lebar sama |
| `spacer()` / `spacer(px)` | Ruang kosong |

Property umum: `width height min_width min_height max_width max_height grow padding gap align justify visible opacity bg bg2 gradient fg border border_width radius font size weight`.

- `padding`: angka, `{vertikal, horizontal}`, atau `{atas, kanan, bawah, kiri}`.
- `align`/`justify`: `start center end stretch`, ditambah `between` untuk justify.
- `place` untuk child dari `stack`: `fill center left right top bottom top-left top-right bottom-left bottom-right`.
- `bg2` + `gradient = "vertical"` untuk membuat gradient.
- `x`, `y`: posisi bebas di dalam `stack`. `rotate` (derajat), `scale`, `shift_x`, `shift_y`: transform tanpa mengubah layout. Area klik mengikuti bentuk hasil transform.
- `shadow = 12` atau `{ blur, x, y, color }`. `clip = true` memotong konten mengikuti `radius`.
- `tooltip = "..."`, `cursor = "hand|text|move|cross|resize-h|resize-v|wait"`.
- Teks: `markup = true` untuk `<b>` dan `<span foreground=...>` (teks dari luar harus di-escape dengan `y.escape`). Image: `fit = "cover"`, dan `tint = true` untuk mewarnai icon dengan `fg`.
- `transition = 180` (ms) memberi animasi saat `width height opacity value x y rotate scale shift_x shift_y` dan semua warna berubah. `easing = "out|linear|in|in-out|back|spring"`.
- `hover = { bg = "#333" }` berlaku selama kursor ada di atas widget.
- `on_click on_scroll on_enter on_leave on_motion on_drag on_release` menerima `e` yang berisi `node button dir x y w h`.
- `ref = function(node) ... end` memberi akses ke node, dan `node:set("bg", "#fff")` mengubahnya langsung.

### Dynamic children

```lua
y.row { children = function() return { ... } end }          -- di-build ulang setiap ada perubahan
y.row { each = { key = "id", items = fn, build = fn } }     -- node yang sudah ada tetap dipakai
```

Pakai `each` untuk list yang butuh animasi. Argumen `build` adalah reactive state, jadi baca field-nya di dalam function.

### State

```lua
local s = y.state { n = 0 }
y.text { text = function() return "n = " .. s.n end }
s.n = s.n + 1
y.effect(function() print(s.n) end)
```

`y.persist("nama", { ... })` cara pakainya sama, tapi isinya tetap ada setelah reload dan restart (`{ disk = false }`: hanya bertahan saat reload).

Yang di-track hanya field level pertama. Untuk table, ganti seluruh table-nya (`s.list = baru`), jangan ubah isinya.

### Window

```lua
y.panel { edge = "top", monitor = 1, height = 30, margin = { 8, 10, 0, 10 }, reserve = true, ... }
local p = y.popup { build = function() return y.column { ... } end }    -- p:toggle(e.node)
local o = y.overlay { anchor = "bottom", margin = 60, open = false, build = ... }  -- o:flash(1.5)
y.overlay { anchor = "top-right", layer = "below", click_through = true, build = ... }   -- widget desktop
y.window { title = "...", width = 400, height = 300, build = ... }      -- window biasa
local m = y.menu { { "Label", fn }, "-", { "Lainnya", menu = { ... } } }   -- m:open(e.node)
```

`popup` memegang keyboard selama terbuka: `Escape` untuk menutup, `Tab` untuk pindah text field, dan `on_key = function(e) ... end` menerima `e.key e.text e.ctrl e.shift e.alt e.super` (return `true` kalau key-nya sudah di-handle). Selama `popup:capture(true)` aktif, semua key masuk ke `on_key`, termasuk `Super` dan shortcut milik window manager. Ini yang dipakai untuk merekam shortcut. Popup yang dibuka dari popup lain menjadi submenu. `side = "right"` menentukan sisi munculnya. Dengan `anchor = "center"`, popup muncul di tengah layar dan tidak menempel ke widget. `overlay { when = fn }` tampil selama `fn` bernilai true.

Isi popup dan overlay baru di-build saat dibuka, dan memory-nya dibebaskan saat ditutup.

### Waktu, proses, sistem

```lua
y.clock("%H:%M")                 -- reactive function
y.every(5, fn)  y.after(1, fn)   -- me-return function untuk cancel
y.exec("firefox")                -- jalan terpisah dari yazna
y.spawn("cmd", function(out, code) end)
y.listen("pactl subscribe", function(line) end)
y.run(function() local out = y.spawn("cmd"); y.sleep(1) end)
y.read("/sys/class/...")         -- baca file tanpa proses baru

y.sys.cpu mem mem_used mem_total battery charging temp net_down net_up
y.wm.desktops current title class     y.goto_desktop(i)
y.wm.windows   -- { id title class desktop focused urgent minimized }
y.wm.focus(id) close(id) minimize(id) move(id, desktop)
y.bind("Super+space", fn)            -- global hotkey
y.on_idle(300, on_idle, on_resume)
y.on("nama", function(arg) return "balasan" end)     -- yazna msg nama arg
y.monitors()
y.config { font = "Inter", size = 13, fg = "#eee", fps = 60, memory_limit = 64 }
```

### Service

Setiap service baru jalan saat pertama kali dipakai di config.

```lua
y.search("fire")  y.apps()  y.launch(app)                    -- aplikasi .desktop
y.svg("wifi-4", 20, { fg = "#fff" })                      -- icon SVG dari folder icons/, diwarnai dengan fg
y.window_icon(w.class)  y.window_app(w.class)             -- nama icon, dan aplikasinya
y.window_preview(w.id, 220, 130)                         -- live preview window (butuh compositor)
y.hover_card { delay, build }  :enter(node, data) :leave() -- card yang muncul saat hover
y.files(folder)                                          -- nama file di dalam folder
y.audio.volume  .muted      y.audio:set(0.5) :change(0.05) :toggle_mute()
y.backlight.level           y.backlight:set(0.8) :change(-0.05)   -- nil kalau tidak ada
y.media.player .title .artist .album .art .playing      y.media.toggle() .next() .previous()
y.media.length .players  y.media.select(name)  y.media.position(function(seconds) end)
y.media.seekable  y.media.seek(seconds)

local n = y.notifications   -- n.popups, n.history, n.dnd
n.timeout = { [0] = 4, [1] = 8, [2] = 0 }              -- detik per urgency, 0 = tidak hilang
n:dismiss(id)  n:invoke(id, "action-key")  n:clear()
-- tiap notifikasi: id app summary body urgency icon pixels actions default value time

y.i3.mode .workspaces .connected      y.i3.cmd("...")  y.i3.on("window", fn)
y.lock_now()  y.lock_now("systemctl suspend")

y.process { cmd, on_line, on_exit }   y.socket(path, fn)   y.watch(path, fn)
y.json.encode(v)  y.json.decode(s)    y.animate { from, to, duration, easing, loop, on }
y.mix(a, b, 0.5)  y.alpha(c, 0.5)     y.palette("image.jpg", 6)   -- warna dominan

y.bus.call { bus = "system", dest = ..., path = ..., iface = ..., member = ..., sig = "s", args = { "x" },
  reply = function(ok, ...) end }
y.bus.on { iface = ..., member = ..., fn = function(...) end }
```

Hindari `y.every(1, function() y.spawn("date") end)` karena itu membuat proses baru setiap detik. Pakai `y.clock`, `y.sys`, atau `y.read`.

## Keterbatasan

- Belum didukung: GPU shader, blur di belakang panel (pakai picom), dan drop file ke widget (Yazna hanya tahu ada file yang sedang di-drag di atasnya).
- i3 selalu menyediakan ruang untuk dock atas dan bawah, walaupun `reserve = 0`.
- i3 tidak punya dock samping. Panel `left`/`right` tetap tampil, tapi ruangnya harus kamu sediakan sendiri dengan `gaps left 40`.
- Tray memakai protokol XEmbed, sama seperti i3bar. Aplikasi yang hanya mendukung StatusNotifier tidak akan muncul.
- Text field belum mendukung text selection, IME, dan dead key.
- Audio lewat `pactl` (PulseAudio, atau PipeWire dengan `pipewire-pulse`).
- Tanpa compositor, panel transparan menampilkan wallpaper (yang di-set lewat `feh`, `nitrogen`, dll.), bukan window di belakangnya.

## Development

- `make debug` mem-build `yazna-debug` dengan ASan/UBSan. Pakai hanya untuk mencari bug, karena RAM-nya jauh lebih besar.
- `make test` menjalankan test di Xvfb (butuh `xvfb openbox xdotool x11-utils x11-xserver-utils`, opsional `dbus xclip`).
- `YAZNA_DEBUG=1` menampilkan error dari X.
- Gambaran tiap modul ada di bagian atas `src/yazna.h`.

## Dukung proyek ini

Yazna gratis dan open source. Kalau Yazna membantumu membuat desktop sendiri, kamu bisa mentraktir pembuatnya segelas kopi ☕

[![Trakteer](https://img.shields.io/badge/Trakteer-mdiaznf23-BE1E2D?style=for-the-badge)](https://trakteer.id/mdiaznf23)
[![PayPal](https://img.shields.io/badge/PayPal-mdiaznf23-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/paypalme/mdiaznf23)

- **Trakteer** — untuk pendukung di Indonesia (QRIS, e-wallet, transfer bank).
- **PayPal** — untuk pendukung dari luar negeri.

Dukungan lain juga sangat berarti: beri ⭐ di repo ini, laporkan bug lewat [Issues](https://github.com/MDiaznf23/yazna/issues), atau kirim pull request.

## Lisensi

MIT, lihat [LICENSE](LICENSE). Icon di `examples/icons` memakai lisensi Apache 2.0.
