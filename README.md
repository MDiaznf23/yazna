# Yazna

Framework UI desktop untuk X11 (i3, openbox, dan WM lain yang mengikuti EWMH). Inti ditulis dalam C, tampilan ditulis dalam Lua.

Mau membuat widget sendiri? Mulai dari [docs/panduan.md](docs/panduan.md).

```lua
local y = yazna
y.panel { edge = "top", height = 28, bg = "#1b1d23", padding = { 0, 12 }, gap = 12,
  y.text { text = function() return y.wm.title end, grow = 1 },
  y.text { text = y.clock("%H:%M") },
}
```

Properti yang diisi **fungsi** akan ikut berubah sendiri saat state yang dibacanya berubah.

## Pasang

```sh
# Debian / Ubuntu / Mint
sudo apt install build-essential pkg-config libluajit-5.1-dev libpango1.0-dev libcairo2-dev \
  libxcb1-dev libxcb-randr0-dev libxcb-shape0-dev libxcb-xfixes0-dev libxcb-composite0-dev \
  libxcb-damage0-dev libxcb-xkb-dev libxcb-xtest0-dev libxkbcommon-x11-dev libdbus-1-dev libjpeg-dev \
  libxcb-screensaver0-dev libpam0g-dev
sudo apt install librsvg2-2 papirus-icon-theme pulseaudio-utils     # opsional: ikon SVG, volume
# Arch
sudo pacman -S --needed base-devel luajit pango cairo libxcb libxkbcommon-x11 dbus libjpeg-turbo pam
sudo pacman -S --needed librsvg papirus-icon-theme libpulse     # opsional: ikon SVG, volume

make
sudo make install
mkdir -p ~/.config/yazna && cp examples/{config,lock,dock}.lua ~/.config/yazna/
yazna
```

Simpan `config.lua` dan Yazna memuat ulang sendiri. Kalau config salah, tampilan lama tetap jalan dan errornya muncul di stderr.

**i3** (`~/.config/i3/config`): hapus blok `bar { }`, lalu tambahkan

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

Blok `bar { }` harus dihapus supaya tray pindah ke Yazna: hanya satu program yang boleh memegang tray. Begitu juga notifikasi, matikan `dunst` bila memakainya. Kalau salah satunya masih dipegang program lain, Yazna memberi tahu di stderr.

**openbox**: tambahkan `yazna &` ke `~/.config/openbox/autostart`, dan di `rc.xml`

```xml
<keybind key="W-d"><action name="Execute"><command>yazna msg launcher</command></action></keybind>
<keybind key="XF86AudioRaiseVolume"><action name="Execute"><command>yazna msg volume +5</command></action></keybind>
```

## Contoh

| File | Isi |
|---|---|
| `examples/config.lua` | shell lengkap: bar, launcher, notifikasi, media, menu daya |
| `examples/galeri.lua` | semua alat dasar dalam satu window |
| `examples/dock.lua` | dock dengan daftar window; muat dengan `require "dock"` |
| `examples/lock.lua` | layar kunci |
| `examples/minimal.lua` | bar tiga baris |

## Layar kunci

`yazna lock` mengunci sesi dengan password login-mu lewat PAM. `yazna -c lock.lua` menampilkan pratinjau tanpa mengunci.

- Perintahnya baru kembali setelah layar terkunci, jadi `yazna lock && systemctl suspend` aman.
- Kunci otomatis setelah diam 10 menit, taruh di config: `y.on_idle(600, function() y.lock_now() end)`.
- `lock.lua` yang error atau macet diganti tampilan polos; layar tetap terkunci.
- Pengunci yang mati dijalankan ulang oleh proses pengawas. Selama jeda itu (kurang dari sedetik) layar terbuka. Ini batas X11.
- **Coba pertama kali dengan TTY lain siap** (`Ctrl+Alt+F2`, login). Kalau password-mu tidak diterima: `pkill -9 -f "yazna lock"`, sekali untuk semua prosesnya.
- Arch memakai `pam_faillock`: salah tiga kali mengunci akun selama 10 menit, sama seperti di layar login.

## Perintah

`yazna [-c file]` · `yazna lock [-c file]` · `yazna msg <nama> [arg...]` · bawaan: `reload`, `quit`, `stats`

## API

### Widget

| Fungsi | Isi |
|---|---|
| `row`, `column`, `stack` | wadah: berjajar, menurun, bertumpuk |
| `text { text = "..." }` | teks; memendek dengan `…` bila ruang kurang, `wrap = true` + `width` untuk banyak baris |
| `image { src = "x.png", width = 24 }` | PNG, JPEG, SVG; dikecilkan ke ukuran tampil |
| `icon("firefox", 24)` | ikon dari tema (`y.config { icon_theme = "Papirus-Dark" }` untuk memaksa tema) |
| `slider { value = fn, on_change = fn }` | bisa digeser dan di-scroll; `on_done(v)` saat dilepas |
| `input { placeholder = "...", on_change = fn, on_submit = fn }` | kolom teks, hanya di dalam popup; `password = true` untuk menyamarkan |
| `tray { size = 18, gap = 8 }` | system tray; pasang satu saja. Jumlah ikon: `y.wm.tray` |
| `bar`, `arc` | progres; `value` 0..1, `fg` isi, `bg` jalur, `thickness` untuk arc |
| `graph { points = 60 }` | grafik; `node:set("push", 0.4)` menambah titik |
| `spacer()` / `spacer(px)` | ruang kosong |

| `canvas { draw = fn }` | gambar bebas, lihat panduan |
| `scroll { max_height = 300 }`, `grid { columns = 3 }` | isi panjang; kolom sama lebar |

Properti umum: `width height min_width min_height max_width grow padding gap align justify visible opacity bg bg2 gradient fg border border_width radius font size weight`.

- `padding`: angka, `{vertikal, horizontal}`, atau `{atas, kanan, bawah, kiri}`.
- `align`/`justify`: `start center end stretch`, dan `between` untuk justify.
- `place` untuk anak `stack`: `fill center left right top bottom top-left top-right bottom-left bottom-right`.
- `bg2` + `gradient = "vertical"` membuat gradasi.
- `x`, `y`: posisi bebas di dalam `stack`. `rotate` (derajat), `scale`, `shift_x`, `shift_y`: transformasi tanpa mengubah tata letak; klik ikut bentuk hasilnya.
- `shadow = 12` atau `{ blur, x, y, color }`; `clip = true` memotong isi mengikuti `radius`; `max_height`.
- `tooltip = "..."`, `cursor = "hand|text|move|cross|resize-h|resize-v|wait"`.
- teks: `markup = true` untuk `<b>`, `<span foreground=...>` (bungkus teks luar dengan `y.escape`). Gambar: `fit = "cover"`, `tint = true` mewarnai ikon dengan `fg`.
- `transition = 180` menganimasikan perubahan `width height opacity value x y rotate scale shift_x shift_y` dan semua warna (ms); `easing = "out|linear|in|in-out|back|spring"`.
- `hover = { bg = "#333" }` berlaku saat kursor di atasnya.
- `on_click on_scroll on_enter on_leave on_motion on_drag on_release` menerima `e` berisi `node button dir x y w h`.
- `ref = function(node) ... end` memberi akses ke node; `node:set("bg", "#fff")` mengubahnya langsung.

### Anak yang dinamis

```lua
y.row { children = function() return { ... } end }          -- dibuat ulang tiap berubah
y.row { each = { key = "id", items = fn, build = fn } }     -- node lama dipertahankan
```

Pakai `each` untuk daftar yang perlu animasi. Argumen `build` adalah state reaktif, jadi baca field-nya di dalam fungsi.

### State

```lua
local s = y.state { n = 0 }
y.text { text = function() return "n = " .. s.n end }
s.n = s.n + 1
y.effect(function() print(s.n) end)
```

`y.persist("nama", { ... })` sama, tapi isinya bertahan setelah reload dan restart (`{ disk = false }`: reload saja).

Yang dilacak hanya field tingkat pertama. Untuk tabel, ganti seluruh tabelnya (`s.list = baru`), jangan ubah isinya.

### Window

```lua
y.panel { edge = "top", monitor = 1, height = 30, margin = { 8, 10, 0, 10 }, reserve = true, ... }
local p = y.popup { build = function() return y.column { ... } end }    -- p:toggle(e.node)
local o = y.overlay { anchor = "bottom", margin = 60, open = false, build = ... }  -- o:flash(1.5)
y.overlay { anchor = "top-right", layer = "below", click_through = true, build = ... }   -- widget desktop
y.window { title = "...", width = 400, height = 300, build = ... }      -- window biasa
local m = y.menu { { "Label", fn }, "-", { "Lainnya", menu = { ... } } }   -- m:open(e.node)
```

`popup` memegang keyboard selama terbuka: `Escape` menutup, `Tab` pindah kolom teks, dan `on_key = function(e) ... end` menerima `e.key e.text e.ctrl e.shift e.alt` (kembalikan `true` bila sudah ditangani). Popup yang dibuka dari dalam popup lain menjadi submenu. `side = "right"` mengatur sisinya. Dengan `anchor = "center"` popup mengambang di layar, tidak menempel ke widget. `overlay { when = fn }` tampil selama `fn` bernilai benar.

Isi popup dan overlay baru dibuat saat dibuka, dan memorinya dilepas saat ditutup.

### Waktu, proses, sistem

```lua
y.clock("%H:%M")                 -- fungsi reaktif
y.every(5, fn)  y.after(1, fn)   -- mengembalikan fungsi pembatal
y.exec("firefox")                -- lepas dari yazna
y.spawn("cmd", function(out, code) end)
y.listen("pactl subscribe", function(baris) end)
y.run(function() local out = y.spawn("cmd"); y.sleep(1) end)
y.read("/sys/class/...")         -- baca file tanpa proses baru

y.sys.cpu mem mem_used mem_total battery charging temp net_down net_up
y.wm.desktops current title class     y.goto_desktop(i)
y.wm.windows   -- { id title class desktop focused urgent minimized }
y.wm.focus(id) close(id) minimize(id) move(id, desktop)
y.bind("Super+space", fn)            -- tombol global
y.on_idle(300, fn_diam, fn_kembali)
y.on("nama", function(arg) return "balasan" end)     -- yazna msg nama arg
y.monitors()
y.config { font = "Inter", size = 13, fg = "#eee", fps = 60, memory_limit = 64 }
```

### Layanan

Masing-masing baru menyala saat pertama kali dipakai di config.

```lua
y.search("fire")  y.apps()  y.launch(app)                    -- aplikasi .desktop
y.svg("wifi-4", 20, { fg = "#fff" })                      -- ikon SVG dari folder icons/, diwarnai fg
y.window_icon(w.class)  y.window_app(w.class)             -- nama ikon, dan entri aplikasinya
y.window_preview(w.id, 220, 130)                         -- isi window, langsung (butuh compositor)
y.hover_card { delay, build }  :enter(node, isi) :leave() -- kartu saat hover
y.files(folder)                                          -- nama isi folder
y.audio.volume  .muted      y.audio:set(0.5) :change(0.05) :toggle_mute()
y.backlight.level           y.backlight:set(0.8) :change(-0.05)   -- nil bila tidak ada
y.media.player .title .artist .album .art .playing      y.media.toggle() .next() .previous()
y.media.length .players  y.media.select(name)  y.media.position(function(detik) end)
y.media.seekable  y.media.seek(detik)

local n = y.notifications   -- n.popups, n.history, n.dnd
n.timeout = { [0] = 4, [1] = 8, [2] = 0 }              -- detik per urgensi, 0 = tidak hilang
n:dismiss(id)  n:invoke(id, "kunci-aksi")  n:clear()
-- tiap notifikasi: id app summary body urgency icon pixels actions default value time

y.i3.mode .workspaces .connected      y.i3.cmd("...")  y.i3.on("window", fn)
y.lock_now()  y.lock_now("systemctl suspend")

y.process { cmd, on_line, on_exit }   y.socket(path, fn)   y.watch(path, fn)
y.json.encode(v)  y.json.decode(s)    y.animate { from, to, duration, easing, loop, on }
y.mix(a, b, 0.5)  y.alpha(c, 0.5)     y.palette("gambar.jpg", 6)   -- warna dominan

y.bus.call { bus = "system", dest = ..., path = ..., iface = ..., member = ..., sig = "s", args = { "x" },
  reply = function(ok, ...) end }
y.bus.on { iface = ..., member = ..., fn = function(...) end }
```

Contoh pemakaian semuanya ada di `examples/config.lua`.

Hindari `y.every(1, function() y.spawn("date") end)`: itu membuat proses baru tiap detik. Pakai `y.clock`, `y.sys`, atau `y.read`.

## Batasan saat ini

- Belum ada: shader GPU, blur di belakang panel (pakai picom), pratinjau isi window lain, drag and drop antar-aplikasi.
- i3 selalu menyediakan ruang untuk dock atas/bawah, walau `reserve = 0`.
- Tray memakai protokol XEmbed, sama seperti i3bar. Aplikasi yang hanya mendukung StatusNotifier tidak muncul.
- Kolom teks belum mendukung seleksi, IME, dan tombol mati (dead key).
- Audio lewat `pactl` (PulseAudio atau PipeWire dengan `pipewire-pulse`).
- i3 tidak punya dock samping. Panel `left`/`right` di i3 tetap tampil, tetapi ruangnya harus disediakan sendiri dengan `gaps left 40`.
- Tanpa compositor, transparansi panel menampilkan wallpaper (perlu diset lewat `feh`, `nitrogen`, dsb.), bukan window di belakangnya.

## Mengembangkan

`make debug` membuat `yazna-debug` dengan ASan/UBSan, khusus mencari bug karena RAM-nya jauh lebih besar. `make test` menjalankan uji di Xvfb (butuh `xvfb openbox xdotool x11-utils x11-xserver-utils`, opsional `dbus xclip`), `YAZNA_DEBUG=1` mencetak error X. Peta modul ada di kepala `src/yazna.h`.

## Lisensi

MIT, lihat [LICENSE](LICENSE). Ikon di `examples/icons` berlisensi Apache 2.0.
