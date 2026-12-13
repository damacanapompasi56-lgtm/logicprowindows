# MixDesk

Windows için kişisel, miks odaklı DAW (C++ / JUCE).

**Şu anki faz: 11**
- Proje: JSON (`.mixdesk`): kanallar, fader/pan, ses yolları, plug-in ve durumları, send/routing. **File**: New, Open, Open Recent, Save, Save As (Ctrl+N/O/S, Ctrl+Shift+S).
- Bounce (Ctrl+E): offline WAV, 24-bit / 32-bit float, örnekleme hızı seçimi.
- Kaydedilmemiş değişiklikte uyarı (plug-in penceresindeki değişiklikler dahil).
- Undo/Redo (Ctrl+Z / Ctrl+Y): fader, pan, mute/solo, insert, send (hedef, seviye, pre/post), çıkış.

**Faz 4**
- Kanal başına send (hedef, seviye, pre/post), Aux (bus) kanalları, çıkış yönlendirme.
- Kanal ekle (**+ Kanal** = Audio, **+ Aux** = bus), sağ tıkla yeniden adlandır/renk/sil; mono/stereo, faz çevirme.
- Fader grupları (1-8): grup kanalları dB farkını koruyarak birlikte oynar; projeyle kaydedilir.
- Tracks zaman çizelgesi: kanal başına iz, region sürükle/kes (S, Cut aracı)/taşı/kopyala (Ctrl+sürükle, Ctrl+C/V/D), ses dosyası sürükle-bırak.
- Zoom (Ctrl+tekerlek), snap-to-grid, tempo, ölçü, metronom; fader/pan/plugin parametresi otomasyonu (Off/Read/Touch/Latch/Write, çizgi ve Shift+sürükle eğri çizimi).
- Ses kartı girişinden kayıt: kanalda **R** (kayda hazırla), **Rec** veya `R` tuşu; take'ler region olarak izine düşer.

## Görünüm turu

Mixer, MixDesk'e özgü temayla çiziliyor (`src/Look.h`, renkler `src/Doc.h` içinde `theme`). `DeskLook` artık `Main.cpp`'de bağlı. Derleme ve görsel kontrol henüz yapılmadı.

## Faz 7: motor ve kararlılık

- Plug-in gecikme telafisi (kanal, bus, send, metronom, bounce, kayıt).
- Ses thread'i kilitte uyumaz (kısa bekleme, olmazsa bir sessiz blok); bellek ayırmaz, disk okumaz (sesler baştan RAM'e alınır).
- `processBlock` içinde çöken plug-in bypass edilir ve uyarı çıkar. Kendi thread'i, editörü veya bellek bozması yakalanamaz.
- Üst çubukta CPU yükü. Buffer size ve ASIO: **Audio...** penceresi.
- Eksik: diskten akış (uzun dosya açılırken arayüz bekler), otomasyonda gecikme telafisi.

## Faz 8: Channel EQ ve plug-in penceresi

- Yerleşik 8 bant **Channel EQ** (`src/Eq.h`): sürüklenebilir noktalar, analizör; strip'teki EQ alanı gerçek eğriyi gösterir, tıklayınca açılır.
- Plug-in pencereleri koyu başlıklı: kapat, bypass, preset okları, link. Derleme ve görsel kontrol henüz yapılmadı.

## Faz 9: region bağlam menüsü

- Tracks'te region'a sağ tık: Edit / Audio / Timing bölümleri (`src/RegionOps.h`). Split (playhead/cursor), Join, Copy/Paste/Duplicate, Rename, renk, Mute, Lock, Loop; Reverse, Normalize, Gain, Fade (süre+eğri), Crossfade, Transpose, Time Stretch, Bounce in Place, New Sample File; Snap, Quantize (transient), BPM'e uydur.
- Cut aracı: bas, sürükle (Shift = ince, Alt = snap ters, büyüteç), bırak = kes. Çoklu seçim (Shift, kutu, Ctrl+A); kısayollar S/J/M/L.
- Her işlem tek Undo adımı; orijinal ses dosyası değişmez (yeni sesler `Documents/MixDesk/Audio`). Derleme ve görsel kontrol henüz yapılmadı.

## Faz 10: Reverse Reverb

- Region sağ tık → Audio → **Reverse Reverb...** (`src/RevDialog.h`, `src/ReverseReverb.h`, `src/ReverseOps.h`). Kesilmiş küçük bir region (ör. ilk hece) için.
- Süre: saniye ya da BPM'e göre nota değeri (1/16 ... 4 bar); BPM varsayılan olarak proje BPM'i, elle değiştirilebilir.
- Reverb: yerleşik (oda, damping, wet, pre-delay) ya da yüklü bir VST3 efekti (ayarı projeyle kaydedilir).
- Ritmik gate (tremolo / trance gate, eşikli gate değil): açık/kapalı, hız (1/4 ... 1/32, triplet'ler ya da Hz), derinlik, duty, şekil (kare, sinüs, rampa yukarı/aşağı), attack/release, faz, 16 adımlı pattern. Dalga şekli pencerede önizlenir; gate proje grid'ine hizalıdır.
- İşlem: region ters çevrilir, reverb uygulanır, tekrar çevrilir; kuyruk yükselip orijinal region'ın başlangıcında biter. Sonuç yeni bir region olarak (kendi ses dosyası) region'ın hemen öncesine, seçilen ize konur. Orijinal değişmez. Region'ın öncesinde yer yoksa uyarır.
- **Preview**: swell + region birlikte dinlenir. Swell region'ına çift tık: ayarlar yeniden açılır, yeniden render (eski swell yerine geçer). Ayarlar projeyle kaydedilir.
- Her render tek Undo adımı. `--selftest` swell süresi/hizası, gate ve yer yok durumunu da dener. Derleme ve görsel kontrol henüz yapılmadı.

## Faz 11: Event FX

- Region sağ tık → **Event FX...** (`src/EventFx.h`): yalnız o region'dan geçen 6 slot (bypass, sürükle-sırala, çift tık = plug-in penceresi), **Pre-Strip** (varsayılan) / **Post-Strip** anahtarı. Projeyle kaydedilir.
- Region'da **FX** rozeti (çift tık pencereyi açar). Plug-in'ler yalnız region ve kuyruğu boyunca çalışır (kuyruk en çok 30 s); gecikme telafilidir.
- Sınırlar: Event FX değişikliklerinde Undo yok. Post-Strip, region süresince kanalın o anki sinyalini işler (aynı izde üst üste binen Post region'lar sinyali katlar). Stop kuyruğu keser. Render ile yapılan Join, Event FX'i düşürür. Derleme ve görsel kontrol henüz yapılmadı.

## Derleme

GitHub Actions `build` iş akışı → `MixDesk-windows` artifact.

Yerel: `cmake -B build -A x64 && cmake --build build --config Release`
