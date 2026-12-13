# Logic Pro referans notları

Kaynak: `referans/*.jpg` (7 dosya var, 9 değil). Hepsi telefon ekran görüntüsü, çok düşük çözünürlük (ekran içi ~660 px genişlik).
Bu yüzden px ve hex değerleri **tahmindir**: görüntüden okunan oranlar + Logic Pro 10.x arayüzünün bilinen değerleri. Görselleri tekrar açma, bu dosyayı kullan.

## Ekranlar

| Dosya | Ekran | Durum |
|---|---|---|
| mixer.jpg | Mixer (Single/Tracks/All, tip butonları, strip'ler) | **Bu tur** |
| anapencerefalan.jpg | Ana pencere: control bar, Inspector, Tracks, Editor | sonraki faz |
| düzenlemevezamançizgisi.jpg | Arrange: track header, ruler, playhead, region | sonraki faz (Tracks'e kısmen benzer çizim) |
| liveloopsekranı.jpg | Live Loops hücre ızgarası | sonraki faz |
| pianoroll.jpg | Piano Roll | sonraki faz |
| stepsequencer.jpg | Step Sequencer | sonraki faz |
| settingsfalan.jpg | Settings (General, sekmeli) | sonraki faz (Audio ayar penceresi şimdilik mevcut) |
| (yok) | EQ, plugin penceresi | sonraki faz |

## Genel (tüm ekranlar)

- Koyu gri, mavi vurgu. Pencere/mixer zemini `#262626`; paneller `#2d2d2d`; üst araç çubuğu `#3a3a3a` → `#2c2c2c` dikey degrade.
- Kenar çizgisi 1 px `#141414` (koyu) + 1 px `#4a4a4a` üst parlak çizgi (kabartma).
- Metin: normal `#d2d2d2`, soluk `#8a8a8a`, vurgu mavi `#3b8be8`.
- Yazı: sans (SF/Helvetica benzeri, Windows'ta Segoe UI); strip etiketleri 9 px, değerler 10 px, menü/araç çubuğu 11 px.
- Köşe yarıçapı: butonlar/slotlar 3 px; pencere 8 px.
- Seçili/aktif buton: mavi `#2f78d6` → `#1f62bb` degrade, beyaz metin.
- Normal buton: `#4a4a4a` → `#3a3a3a` degrade, 1 px `#1c1c1c` kenar, üstte 1 px `#5a5a5a` iç parlama.

## Mixer (mixer.jpg)

**Üst çubuk (yükseklik ≈ 22 px, `#3a3a3a`→`#2e2e2e`):**
- Solda: geri oku, `Edit ⌄`, `Options ⌄`, `View ⌄`, `Sends on Faders` + açılır kutu (Off).
- Ortada: `Single | Tracks | All` bölmeli buton grubu (Tracks seçili, mavi).
- Sağda: tip filtreleri `Audio | Inst | Aux | Bus | Input | Output | Master/VCA | MIDI` tek bölmeli grup, hepsi mavi (aktif), ayırıcı 1 px koyu çizgi. Yanında iki küçük görünüm ikonu.

**Strip sütunu:** soldaki etiket sütunu (≈ 52 px, `#8a8a8a` 8 px yazı): Audio Device, Setting, Gain Reduction, EQ, MIDI FX, Input, Audio FX, Sends, Output, Group, Automation, Track Icon, Pan, VCA, dB, (fader), Mute/Solo, Name.

**Strip (genişlik ≈ 76 px, aralarında 1 px `#1a1a1a` ayırıcı):**
- Zemin: dikey degrade `#363636` (üst) → `#2c2c2c` (alt).
- Yukarıdan aşağıya (yükseklikler ≈ px):
  1. Setting (14): gri buton, "Setting" soluk metin
  2. Gain Reduction / EQ küçük alan (30): koyu `#1e1e1e` kutu, içinde mavi-yeşil EQ eğrisi (`#4fa8d8`)
  3. MIDI FX (14): boş koyu slot (yeşil `#1d9a3a` doluysa)
  4. Input (14): `○ Input 1` gri buton, mavi link ikonu
  5. Audio FX (5 slot × 12): boşken koyu `#202020` çubuk; dolu slot mavi `#2a6fc4`→`#2260ad` degrade, beyaz 9 px metin
  6. Sends (3 slot × 12): dolu mavi `#2a6fc4`, sağında küçük gri daire (pre/post)
  7. Output (14): gri buton "Stereo Out"
  8. Group (14): koyu boş slot
  9. Automation (14): yeşil metinli `Read` (`#3fcf5f`), koyu yeşil zemin `#1b3a24`; Off durumunda gri
  10. Track Icon (22): renkli ikon dairesi (kanal rengi)
  11. Pan (26): yuvarlak döner düğme, Ø ≈ 20 px, koyu gri gövde `#4c4c4c`→`#2e2e2e`, üstte kanal rengi yay göstergesi (yeşil `#3fcf5f`), altında değer kutusu
  12. dB kutuları (14): iki küçük koyu kutu yan yana (fader değeri beyaz, peak yeşil `#3fcf5f`, kırpılırsa kırmızı)
  13. Fader + meter (≈ 130 px): solda dB ölçek (+6, 0, 3, 6, 10, 15, 20, 30, 40, 60; 7 px `#8a8a8a`), ortada fader oluğu, sağda meter
  14. Mute/Solo (16): `M` `S` yan yana, 24×14
  15. Name çubuğu (16): kanal tipine göre düz renk, beyaz 10 px metin, ortalı

**Fader:** oluk 4 px geniş, `#101010`, iç gölge; tutamaç 22×12 px metalik (üst `#d8d8d8` → alt `#8e8e8e`, ortada 1 px koyu çizgi, kenar `#1a1a1a`), alt gölge 1 px.

**Meter:** 6 px genişlik, segment yüksekliği 2 px + 1 px boşluk, zemin `#141414`. Renkler: yeşil `#3fcf5f` (≤ −12 dB), sarı `#e6d02a` (−12…−3), turuncu/kırmızı `#e03a2a` (> −3). Peak hold: 1 segment, 1.5 sn tutulur. L/R iki ince çubuk, 1 px ara.

**Butonlar (M/S/I/R, 24×14, köşe 3):**
- Pasif: `#4a4a4a`→`#3a3a3a`, metin `#c8c8c8`
- Hover: %10 daha açık
- Basılı: degrade ters, `#2a2a2a`
- Aktif: M `#e6c619` (metin koyu), S `#f2e32c` (metin koyu), R `#d6322c` (beyaz metin), I `#e8a020` (metin koyu)

**Kanal tipi isim rengi:** Audio `#2f6fb5`, Instrument `#27a527`, Aux `#c9b400`, Bus `#c0158a`, Master `#7b2fb5`.

**Slot (Insert/Send) çizimi:** 12 px yükseklik, 1 px iç boşluk, köşe 2; boş = `#202020` + 1 px `#151414` kenar; dolu = mavi degrade, bypass = gri `#4a4a4a`, metin soluk.

## Ana pencere / Arrange (sonraki faz notu)

- Control bar ≈ 40 px: sol/sağ ikon grupları (koyu yuvarlak butonlar), ortada transport (oynat yeşil, kayıt kırmızı daire), orta LCD: koyu `#121212`, değerler beyaz, bar/beat/tempo/ölçü, mavi yazı.
- Track header ≈ 18 px yükseklik, M S R I, ikon, isim, mini fader.
- Region: kanal renginde dolgu, üstte 11 px isim şeridi (daha koyu), kenar 1 px koyu; seçili = parlak.
- Ruler ≈ 18 px, bar numaraları 9 px; playhead 1 px beyaz çizgi + üst üçgen.
- Marker şeridi ≈ 12 px, mavi/gri küçük etiketler.

## Live Loops (sonraki faz)
- Hücre ≈ 33×14 px, köşe 3, renk: sarı `#c9a921`, yeşil `#6bbf2a`, turkuaz `#2fbfa6`, mavi `#2d78b0`; boş hücre `#2c2c2c`. Altta sahne tetikleme okları (^).

## Piano Roll (sonraki faz)
- Sol panel (Time Quantize, Strength, Swing, Velocity mavi slider), klavye 28 px, nota renkleri velocity'ye göre yeşil→sarı→kırmızı, ızgara `#1e1e1e` siyah tuş satırı daha koyu.

## Step Sequencer (sonraki faz)
- Satır ≈ 58 px, her adım büyük yuvarlak dikdörtgen (köşe 3), satır rengi: magenta `#c23aa8`, turuncu `#d98a2b`, turkuaz `#5ccfcf`, mavi `#3f7fe0`; kapalı adım aynı rengin %20 koyusu.

## Settings (sonraki faz)
- Üst ikon sekmeleri (General, Audio, Recording, MIDI, Score, Movie, Automation, Control Surfaces, View, My Info), seçili sekme mavi ikon + gri arka plan; alt sekmeli panel, koyu `#262626`, buton gri.
