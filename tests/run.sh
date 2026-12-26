#!/bin/sh
# Uji otomatis. Butuh: Xvfb openbox xdotool xprop xwininfo xrandr
# Opsional: dbus-daemon + dbus-send (notifikasi, media), xclip (tempel)
# pakai: sh tests/run.sh ./yazna
BIN=$(realpath "${1:-./yazna}"); D=:93; T=$(mktemp -d); fail=0
export DISPLAY=$D XDG_RUNTIME_DIR=$T ASAN_OPTIONS=detect_leaks=0
chmod 700 "$T"
Xvfb $D -screen 0 1600x600x24 >/dev/null 2>&1 & XP=$!
sleep 1; openbox >/dev/null 2>&1 & WP=$!
sleep 1
trap 'kill $YP $WP $XP 2>/dev/null; rm -rf "$T"' EXIT
start() { "$BIN" -c "$T/config.lua" >"$T/log" 2>&1 & YP=$!; sleep 1; }
stop() { "$BIN" msg quit >/dev/null; wait $YP; }
is() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "GAGAL $1"; echo "      dapat:  $2"; echo "      harus:  $3"; fail=1; fi; }
msg() { "$BIN" msg "$@"; }
area() { xprop -root _NET_WORKAREA | sed 's/.*= //; s/\(\([^,]*,\)\{3\}[^,]*\).*/\1/'; }
wins() { xwininfo -root -tree | grep -c '"yazna"'; }

cat >"$T/config.lua" <<'L'
local y = yazna
-- panel atas+bawah+kiri: strut & tumpukan
y.panel{ height=30, bg="#222222" }
y.panel{ height=20, bg="#333333" }
y.panel{ edge="bottom", height=24, bg="#222222" }
y.panel{ edge="left", width=40, bg="#444444" }
local R = {}
y.run(function() R.long = #y.spawn("printf '%05000d' 1"); y.sleep(0); R.zero = "ya" end)
R.co = 0
for i = 1, 500 do y.run(function() y.sleep(0.01); R.co = R.co + 1 end) end
y.run(function() local _, code = y.spawn("exit 7"); R.code = code end)
y.run(function() R.multi = y.spawn("printf 'a\\nb\\n'") end)
R.sig = 0
y.listen("printf 'x\\ny\\nz\\n'", function(l) R.sig = R.sig + 1 end)
y.on("get", function(k) return R[k] end)
-- reaktif: dua perubahan dalam satu putaran = satu kali jalan
local s, runs = y.state{ a=1, b=1 }, 0
y.effect(function() local _ = s.a + s.b; runs = runs + 1 end)
y.on("batch", function() local r0 = runs; s.a = s.a + 1; s.b = s.b + 1; y.after(0.05, function() R.batch = runs - r0 end) end)
-- each: node dipertahankan
local L, built = y.state{ items={ {id="a"},{id="b"} } }, 0
y.panel{ edge="right", width=30, y.column{ each={ key="id", items=function() return L.items end,
  build=function(it) built = built + 1; return y.text{ text=function() return it.id end } end } } }
y.on("each", function() L.items = { {id="b"},{id="c"},{id="a"} }; y.after(0.05, function() R.built = built end) end)
y.on("boom", function() local t = {}; while true do t[#t+1] = ("x"):rep(1e5) .. #t end end)
local pop = y.popup{ build=function() return y.box{ width=100, height=50, bg="#555555" } end }
y.on("popup", function() pop:toggle() end)
y.on("inf", function() local z = y.state{ n=0 }; y.effect(function() z.n = z.n + 1 end) end)
y.config{ memory_limit=16 }
L
start
is "strut: area kerja" "$(area)" "40, 50, 1530, 526"
is "spawn: output utuh" "$(msg get long)" 5000
is "sleep(0) selesai" "$(msg get zero)" ya
is "500 coroutine" "$(msg get co)" 500
is "kode keluar" "$(msg get code)" 7
is "output multi-baris" "$(msg get multi)" "a
b"
is "listen per baris" "$(msg get sig)" 3
msg batch >/dev/null; sleep .2; is "update digabung" "$(msg get batch)" 1
msg each >/dev/null; sleep .2; is "each: hanya yang baru dibuat" "$(msg get built)" 3
W=$(wins); msg popup >/dev/null; sleep .2; is "popup buka" "$(wins)" $((W+1))
xdotool mousemove 700 300 click 1; sleep .2; is "klik luar menutup popup" "$(wins)" $W
is "batas memori: error, bukan OOM" "$(msg boom | cut -c1-5)" error
is "masih hidup sesudahnya" "$(msg get zero)" ya
msg inf >/dev/null; sleep .3; is "efek tak berujung dihentikan" "$(msg get zero)" ya
is "pesan tak dikenal ditolak" "$(msg nope | cut -c1-5)" error
"$BIN" -c "$T/config.lua" >/dev/null 2>&1; is "instance kedua ditolak" $? 1
cp "$T/config.lua" "$T/bagus"; echo 'yazna.panel{ hieght=1 }' >"$T/config.lua"; sleep .5
is "config salah: yang lama tetap jalan" "$(msg get zero)" ya
is "pesan error menunjuk salahnya" "$(grep -c "config.lua:1.*\|hieght" "$T/log" | awk '{print ($1>0)}')" 1
ID=$(xwininfo -root -tree | awk '/"yazna".*1600x30/{print $1}')
sed 's/height=30/height=36/' "$T/bagus" >"$T/tmp"; mv "$T/tmp" "$T/config.lua"; sleep .7
is "reload otomatis" "$(area)" "40, 56, 1530, 520"
is "window dipakai ulang" "$(xwininfo -root -tree | awk '/"yazna".*1600x36/{print $1}')" "$ID"
xrandr --setmonitor kiri 800/200x600/150+0+0 screen >/dev/null 2>&1; xrandr --setmonitor kanan 800/200x600/150+800+0 none 2>/dev/null; sleep .3
printf 'for _,m in ipairs(yazna.monitors()) do yazna.panel{monitor=m.index,height=20+m.index*10} end' >"$T/config.lua"; sleep .7
is "panel per monitor" "$(xwininfo -root -tree | awk '/"yazna"/{sub(/\+.*/,"",$(NF-1)); print $(NF-1) $NF}' | sort | tr '\n' ' ')" "800x30+0+0 800x40+800+0 "
stop; is "keluar bersih" $? 0
is "socket dihapus" "$(ls "$T" | grep -c sock)" 0
grep -aE 'runtime error|AddressSanitizer' "$T/log" && fail=1
# config v0.1
cat >"$T/config.lua" <<'L'
yazna.run(function() while true do yazna.set_text("  " .. yazna.spawn("date +'%H:%M:%S'")); yazna.sleep(1) end end)
L
start; is "config v0.1 tetap jalan" "$(area)" "0, 28, 1600, 572"; stop

# ── v0.3: keyboard, slider, ikon, pencarian, D-Bus ──
export XDG_DATA_HOME="$T/data" XDG_DATA_DIRS="$T/none" XDG_STATE_HOME="$T/state" HOME="$T"
mkdir -p "$T/data/applications/sub" "$T/data/icons/hicolor/48x48/apps" "$T/data/icons/hicolor/16x16/apps"
app() { printf '[Desktop Entry]\nType=Application\nName=%s\nExec=%s\n%s\n[Desktop Action x]\nName=Salah\n' "$2" "$3" "$4" >"$T/data/applications/$1.desktop"; }
app peta "Peta Dunia" "$T/tulis %c %U" "Keywords=map;atlas;"
printf '#!/bin/sh\necho "$#:$1" >%s/jalan\n' "$T" >"$T/tulis"; chmod +x "$T/tulis"
app sub/kopi "Kopi" true "Icon=kopi"; app hilang "Hilang" true "NoDisplay=true"; app peti "Peti Mati" true
printf '[Icon Theme]\nName=x\nDirectories=16x16/apps,48x48/apps\n\n[16x16/apps]\nSize=16\nType=Fixed\n\n[48x48/apps]\nSize=48\nType=Fixed\n' >"$T/data/icons/hicolor/index.theme"
echo x >"$T/data/icons/hicolor/48x48/apps/kopi.png"; echo x >"$T/data/icons/hicolor/16x16/apps/kopi.png"
BUS=; if command -v dbus-daemon >/dev/null; then
  eval "$(dbus-daemon --session --fork --print-address=1 --print-pid=1 | { read -r a; read -r p; echo "export DBUS_SESSION_BUS_ADDRESS='$a'; BUS=$p"; })"
fi
cat >"$T/config.lua" <<'L'
local y = yazna
local R = {}
y.on("get", function(k) return R[k] end)
local inp, inp2
local pop; pop = y.popup{ anchor="center", on_key=function(e) R.key = e.key end, on_close=function() R.tutup="ya" end, build=function()
  inp = y.input{ width=200, on_change=function(t) R.teks=t end, on_submit=function(t) R.kirim=t end }
  inp2 = y.input{ width=200, password=true, on_change=function(t) R.sandi=t end }
  return y.column{ bg="#222222", inp, inp2 } end }
y.on("buka", function() pop:open() end)
y.on("cari", function(q) local r = y.search(q); for i,a in ipairs(r) do r[i]=a.name end return table.concat(r, ",") end)
y.on("jalankan", function(q) y.launch(y.search(q)[1]) end)
y.on("ikon", function(n, s) return y.icon_path(n, tonumber(s)) or "nihil" end)
local v = y.state{ x=0.5 }
y.panel{ height=30, y.slider{ width=214, on_change=function(n) R.geser=("%.2f"):format(n) end, on_done=function(n) R.lepas=("%.2f"):format(n) end, value=function() return v.x end } }
if os.getenv("DBUS_SESSION_BUS_ADDRESS") then
  local nt = y.notifications
  y.on("notif", function() local n = nt.popups[1]; return n and #nt.popups .. "|" .. n.summary .. "|" .. n.body .. "|" .. #n.actions or "0" end)
  y.on("riwayat", function() return #nt.history end)
  y.on("tutupsemua", function() nt:clear() end)
end
L
start
msg buka >/dev/null; sleep .2; xdotool type "abc d"; xdotool key eacute; sleep .3
is "ketik (termasuk aksen)" "$(msg get teks)" "abc dé"
xdotool key BackSpace Left Left x; sleep .2; is "kursor & hapus" "$(msg get teks)" "abcx d"
xdotool key ctrl+a Delete End ctrl+w Return; sleep .2; is "ctrl+a, ctrl+w, Enter" "$(msg get kirim)" "bcx "
if command -v xclip >/dev/null; then
  printf 'tem\npel' | xclip -selection clipboard; xdotool key ctrl+v; sleep .4; is "tempel, baris baru jadi spasi" "$(msg get teks)" "bcx tem pel"
fi
xdotool key Tab; xdotool type rahasia; sleep .2; is "Tab pindah kolom" "$(msg get sandi)" rahasia
is "on_key" "$(msg get key)" a
xdotool key Escape; sleep .2; is "Escape menutup popup" "$(msg get tutup)" ya
xdotool mousemove 107 15 mousedown 1 mousemove 157 15; sleep .2; is "slider digeser" "$(msg get geser)" 0.75
xdotool mousemove 900 400; sleep .1; xdotool mouseup 1; sleep .2; is "slider dilepas di luar" "$(msg get lepas)" 1.00
is "cari: urutan & NoDisplay" "$(msg cari pe)" "Peti Mati,Peta Dunia"
is "cari: kata kunci" "$(msg cari atlas)" "Peta Dunia"
is "cari: huruf berurutan" "$(msg cari ptd)" "Peta Dunia"
msg jalankan peta >/dev/null; sleep .3; is "jalankan, %c dan %U" "$(cat "$T/jalan" 2>/dev/null)" "1:Peta Dunia"
msg jalankan peta >/dev/null; is "yang sering dipakai naik" "$(msg cari pe | cut -d, -f1)" "Peta Dunia"
is "ikon: ukuran terdekat" "$(msg ikon kopi 24 | sed 's/.*hicolor//')" "/48x48/apps/kopi.png"
is "ikon: tidak ada" "$(msg ikon zzz 24)" nihil
if [ -n "$BUS" ]; then
  send() { dbus-send --session --print-reply=literal --dest=org.freedesktop.Notifications /org/freedesktop/Notifications "org.freedesktop.Notifications.$@"; }
  N() { send Notify string:uji uint32:$1 string: "string:$2" "string:$3" array:string:ok,Oke dict:string:string: int32:$4 | grep -o '[0-9]*$'; }
  I=$(N 0 "Halo" "<b>tebal</b> &amp; &lt;x&gt;" -1); is "notifikasi masuk" "$(msg notif)" "1|Halo|tebal & <x>|1"
  is "notifikasi diganti, id tetap" "$(N "$I" Baru b 300)" "$I"; is "isi diganti" "$(msg notif)" "1|Baru|b|1"
  sleep .5; is "habis waktu" "$(msg notif) $(msg riwayat)" "0 1"
  N 0 a b 0 >/dev/null; msg reload >/dev/null; sleep .5; is "nama bus bertahan saat reload" "$(N 0 lagi b 0 | wc -l)" 1
  is "metode tak dikenal ditolak" "$(send TidakAda 2>&1 | grep -c 'Error')" 1
fi
stop
# ── v0.4: alat dasar ──
echo '{"a":[1,2.5,"x\u00e9\n",true,null],"b":{"c":-1e3}}' >"$T/x.json"
convert -size 40x40 xc:'#cc2020' \( -size 40x10 xc:'#2020cc' \) -append "$T/p.png" 2>/dev/null
cat >"$T/config.lua" <<'L'
local y = yazna
local R = {}
y.on("get", function(k) return R[k] end)
local v = y.json.decode(y.read(CONFIG_DIR .. "/x.json"))
R.json = #v.a >= 4 and v.a[3] == "xé\n" and v.b.c == -1000 and y.json.decode(y.json.encode(v)).a[2] == 2.5 and "ok"
R.jsonburuk = select(2, y.json.decode('{"a":}')) and "ditolak"
local st = y.persist("uji", { n = 0, l = {} })
local mem = y.persist("ram", { n = 0 }, { disk = false })
y.on("naik", function() st.n = st.n + 1; mem.n = mem.n + 1; st.l = { st.n } end)
y.on("n", function() return st.n .. " " .. mem.n .. " " .. (st.l[1] or "-") end)
local p = y.process { cmd = "sort; exit 3", on_line = function(l) R.sort = (R.sort or "") .. l end, on_exit = function(c) R.keluar = c end }
p:send("c\na\nb\n"); p:finish()
y.watch(CONFIG_DIR .. "/pantau.txt", function() R.pantau = (y.read(CONFIG_DIR .. "/pantau.txt") or "?"):gsub("%s", "") end)
y.bind("Super+F9", function() R.bind = "ya" end)
R.palet = y.palette(CONFIG_DIR .. "/p.png", 2)[1]
R.mix = y.mix("#000000", "#ffffff", 0.5) .. y.alpha("#fff", 0)
y.on_idle(1, function() R.diam = "ya" end, function() R.kembali = "ya" end)
local gambar, geser = 0, y.state{ v = 0 }
local sc, target
local w = y.window { title = "Jendela Uji", class = "uji", width = 300, height = 200, on_close = function() R.tutup = "ya" end, build = function()
  local rows = { height = 60, ref = function(n) sc = n end }
  for i = 1, 20 do rows[i] = y.box { height = 20, on_click = function() R.baris = i end, ref = function(n) if i == 15 then target = n end end } end
  return y.column { y.scroll(rows),
    y.stack { height = 100, y.box { x = 100, y = 20, width = 40, height = 40, rotate = 45, scale = 1.5, on_click = function(e) R.putar = e.x .. "," .. e.y end } },
    y.canvas { height = 20, draw = function(c, w, h) gambar = gambar + 1; local _ = geser.v; c:color("#f00"):rect(0, 0, w, h):fill(); kanvas = c end } }
end }
y.on("lihat", function() target:reveal() end)
y.on("kanvas", function() geser.v = geser.v + 1; y.after(0.1, function() R.gambar = gambar end) end)
y.on("kanvas2", function() return tostring(pcall(function() kanvas:fill() end)) end)
y.on("jendela", function() for _, x in ipairs(y.wm.windows) do if x.class == "uji" then return x.title end end return "-" end)
y.on("tutup", function() for _, x in ipairs(y.wm.windows) do if x.class == "uji" then y.wm.close(x.id) end end end)
y.on("macet", function() while true do end end)
L
start; . /dev/null; sleep .5
is "json" "$(msg get json) $(msg get jsonburuk)" "ok ditolak"
is "proses dua arah" "$(msg get sort) $(msg get keluar)" "abc 3"
is "campur warna" "$(msg get mix)" "#808080ff#ffffff00"
command -v convert >/dev/null && is "palet gambar" "$(msg get palet)" "#cc2020"
msg naik >/dev/null; msg naik >/dev/null; msg reload >/dev/null; sleep .4; is "persist: reload" "$(msg n)" "2 2 2"
echo isi >"$T/t2"; mv "$T/t2" "$T/pantau.txt"; sleep .3; is "pantau file (rename)" "$(msg get pantau)" isi
xdotool key super+F9; sleep .1; is "tombol global" "$(msg get bind)" ya
xset s off 2>/dev/null; sleep 2.3; is "deteksi diam" "$(msg get diam)" ya
xdotool mousemove 5 5; sleep 1.5; is "kembali aktif" "$(msg get kembali)" ya
msg jendela >/dev/null; sleep .2; is "daftar window" "$(msg jendela)" "Jendela Uji"
W=$(xdotool search --class uji | tail -1); eval "$(xwininfo -id "$W" | awk '/Absolute upper-left X/{print "X="$4} /Absolute upper-left Y/{print "Y="$4}')"
xdotool mousemove $((X+50)) $((Y+30)) click 1; sleep .1; is "klik baris" "$(msg get baris)" 2
xdotool click 5; sleep .4; xdotool click 1; sleep .1; is "scroll roda" "$(msg get baris)" 5
msg lihat >/dev/null; sleep .4; xdotool mousemove $((X+50)) $((Y+50)) click 1; sleep .1; is "reveal" "$(msg get baris)" 15
# kotak 40px diputar 45 derajat & skala 1.5: pusat tetap, sudut aslinya kini di luar bentuk
xdotool mousemove $((X+120)) $((Y+100)) click 1; sleep .1; is "klik pada bentuk berputar" "$(msg get putar)" "20,20"
xdotool mousemove $((X+120+38)) $((Y+100)) click 1; sleep .1; is "sudut hasil putaran ikut bisa diklik" "$(msg get putar | cut -d, -f2 | awk '{print ($1<6 || $1>34)}')" 1
A=$(msg get gambar); msg kanvas >/dev/null; sleep .3; B=$(msg get gambar); msg kanvas >/dev/null; sleep .3; is "kanvas ikut state, sekali per perubahan" "$(($(msg get gambar) - B))" 1
is "kanvas di luar draw() ditolak" "$(msg kanvas2)" false
xdotool windowsize "$W" 500 300; sleep .4; is "window bisa diubah ukurannya" "$(xdotool getwindowgeometry "$W" | awk '/Geom/{print $2}' | tr -d '\n')" 500x300
xdotool windowstate --add MAXIMIZED_VERT "$W" 2>/dev/null; xdotool windowstate --add MAXIMIZED_HORZ "$W" 2>/dev/null; sleep .4
A=$(xdotool getwindowgeometry "$W"); msg reload >/dev/null; sleep .5
is "window tetap sama setelah reload" "$(xdotool search --onlyvisible --class uji | tail -1) $(xdotool getwindowgeometry "$W")" "$W $A"
eval "$(xwininfo -id "$W" | awk '/Absolute upper-left X/{print "X="$4} /Absolute upper-left Y/{print "Y="$4}')"
msg jendela >/dev/null; xdotool mousemove $((X+50)) $((Y+30)) click 1; sleep .2; is "dan masih menerima klik" "$(msg get baris)" 2
msg tutup >/dev/null; sleep .3; is "WM menutup window" "$(msg get tutup)" ya
is "callback macet dihentikan" "$(msg macet | cut -c1-5)" error
is "tetap hidup" "$(msg get json)" ok
stop; start; sleep .3; is "persist: restart (disk saja)" "$(msg n)" "2 0 2"
stop
cat >"$T/config.lua" <<'L'
local y = yazna
-- kartu hover: urutan keluar/masuk, pindah langsung, tetap terbuka di atas kartu
local log, isi = {}, "tutup"
local card = y.hover_card { delay = 150, grace = 120, on_close = function() isi = "tutup" end,
  build = function(n) isi = n; return y.box { width = 120, height = 60, bg = "#555555" } end }
local function tombol(n)
  return y.box { width = 100, bg = "#333333", on_enter = function(e) log[#log + 1] = "+" .. n; card:enter(e.node, n) end,
    on_leave = function() log[#log + 1] = "-" .. n; card:leave() end }
end
y.panel { height = 30, align = "stretch", tombol "a", tombol "b" }
y.on("log", function() local r = table.concat(log); log = {}; return r end)
y.on("isi", function() return isi end)
L
xdotool mousemove 700 400; start
xdotool mousemove 150 10; sleep .4; is "kartu hover muncul" "$(msg isi)" b
msg log >/dev/null; xdotool mousemove 50 10; sleep .08; is "keluar sebelum masuk" "$(msg log)" "-b+a"; is "kartu langsung berpindah" "$(msg isi)" a
xdotool mousemove 60 50; sleep .4; is "kartu tetap terbuka di atasnya" "$(msg isi)" a
xdotool mousemove 700 400; sleep .4; is "kartu tertutup saat ditinggal" "$(msg isi)" tutup
xdotool mousemove 50 10; sleep .05; xdotool mousemove 700 400; sleep .4; is "lewat sekilas tidak membuka" "$(msg isi)" tutup
stop
cat >"$T/config.lua" <<'L'
local y = yazna
-- pintasan tetap jalan selama popup memegang keyboard, dan ketikan tidak bocor
local kena, teks = 0, ""
y.bind("super+F8", function() kena = kena + 1 end)
y.bind("F9", function() kena = kena + 10 end)
local pop = y.popup { anchor = "center", build = function() return y.input { width = 200, on_change = function(t) teks = t end } end }
y.on("buka", function() pop:open() end)
y.on("hasil", function() return kena .. " " .. teks end)
L
start; msg buka >/dev/null; sleep .3; xdotool key super+F8; sleep .2; xdotool key F9; sleep .1; xdotool type ab; sleep .1; xdotool key super; sleep .2; xdotool type c; sleep .2
is "pintasan jalan saat popup terbuka" "$(msg hasil)" "11 abc"
stop
cat >"$T/config.lua" <<'L'
local y = yazna
-- Super ditekan: mouse & keyboard dilepas untuk program lain, lalu diambil lagi; fokus pindah = popup menyingkir
local buka = false
local pop = y.popup { anchor = "center", on_close = function() buka = false end, build = function() buka = true; return y.input { width = 200 } end }
y.on("buka", function() pop:open() end)
y.on("status", function() return tostring(buka) end)
L
start
if command -v scrot >/dev/null; then
  msg buka >/dev/null; sleep .3; xdotool keydown super; sleep .1; xdotool key b; (cd "$T" && timeout 6 scrot -s foto.png) & S=$!
  sleep .4; xdotool keyup super; sleep 1.2; xdotool mousemove 100 100 mousedown 1 mousemove 200 200; sleep .1; xdotool mousemove 300 300; sleep .1; xdotool mouseup 1; wait $S
  is "scrot -s jalan saat popup terbuka" "$([ -s "$T/foto.png" ] && echo ya) $(msg status)" "ya true"
  sleep .5; xdotool mousemove 60 400 click 1; sleep .3; is "sesudahnya klik luar tetap menutup" "$(msg status)" false
fi
stop
cat >"$T/config.lua" <<'L'
local y = yazna
-- popup:capture = Super dan pintasan lain masuk ke on_key; kolom teks yang dibuat ulang tetap menerima ketikan
local s, dapat, teks, kena = y.state { n = 0 }, "", "", 0
y.bind("super+F8", function() kena = kena + 1 end)
local pop = y.popup { anchor = "center", on_key = function(e) if e.key == "F8" then dapat = dapat .. (e.super and "S" or "-") .. (e.shift and "s" or "-"); return true end end,
  build = function() return y.column { width = 200, children = function() local _ = s.n; return { y.input { width = 200, on_change = function(t) teks = t end } } end } end }
y.on("buka", function() pop:open() end)
y.on("tangkap", function(a) pop:capture(a == "ya") end)
y.on("ulang", function() s.n = s.n + 1 end)
y.on("hasil", function() return kena .. " " .. dapat .. " " .. teks end)
L
start; msg buka >/dev/null; sleep .3; msg tangkap ya >/dev/null; xdotool key super+shift+F8; sleep .1; xdotool key super+F8; sleep .1; msg tangkap tidak >/dev/null; xdotool key super+F8; sleep .3
msg ulang >/dev/null; sleep .2; xdotool type xy; sleep .2
is "capture menangkap Super, kolom baru menerima ketikan" "$(msg hasil)" "1 SsS- xy"
stop
cat >"$T/config.lua" <<'L'
local y = yazna
-- roda mouse di atas slider: mengubah nilai, kecuali di dalam y.scroll
local luar, dalam, isi = 0.5, 0.5
y.overlay { anchor = "top-left", margin = 0, build = function() return y.column { width = 200, bg = "#000000",
  y.slider { width = 200, height = 40, value = 0.5, on_change = function(v) luar = v end },
  y.scroll { height = 100, fg = "#ffffff", padding = { 0, 12, 0, 0 },
    y.slider { height = 80, value = 0.5, on_change = function(v) dalam = v end }, y.box { height = 300 } } } end }
y.on("hasil", function() return luar .. " " .. dalam end)
L
start; xdotool mousemove 100 20 click 5; sleep .1; xdotool mousemove 100 90; sleep .3
if command -v import >/dev/null; then A=$(import -window root -crop 8x100+190+40 +repage rgb:- | cksum); fi
xdotool click 5; sleep .5
is "roda di atas slider dalam scroll tidak mengubah nilainya" "$(msg hasil)" "0.45 0.5"
if command -v import >/dev/null; then B=$(import -window root -crop 8x100+190+40 +repage rgb:- | cksum); is "scrollbar ikut bergerak" "$([ "$A" != "$B" ] && echo ya)" ya; fi
stop
grep -aE 'runtime error|AddressSanitizer' "$T/log" && fail=1
[ -n "$BUS" ] && kill "$BUS"
exit $fail
