# MixDesk

Windows için kişisel, miks odaklı DAW (C++ / JUCE).

**Şu anki faz: 12** (aşağıda "Faz 12")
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

Grafit tema, mavi vurgu (`src/Look.h`, renkler `src/Doc.h` içinde `theme`), yazı tipi SF Pro (`src/Fonts.h`, exe'ye gömülü).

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

## Faz 12: arayüz yenilemesi, performans, MIDI

- Program adı tek yerde: `CMakeLists.txt` (`APP_NAME`, `APP_VERSION`) → kodda `APP_NAME` (`src/AppInfo.h`), kurulumda da aynısı.
- Yazı tipi: `referans/` (ya da `referans/fontlar/`) içindeki SF Pro dosyaları BinaryData olarak gömülü; ağırlıklar dosya adından, eksik ağırlık en yakına düşer. LCD ve sayaçlarda sabit genişlikli rakamlar.
- Performans: plug-in'ler arka planda yüklenir; bypass ve çıkarma 20 ms crossfade (tık yok); insert/send sınırsız; mixer strip'leri yeniden kurulmaz, statik kısımlar önbellekte; dalga formu tepe önbelleği; sol altta Performans paneli (CPU, disk, RAM, gecikme).
- Plug-in tarama: WaveShell gibi shell dosyaları 30 dk süreyle ve önce taranır, içindeki her plug-in ayrı listelenir. Slot menüsü: arama + üretici/plug-in sütunları (`src/PluginPicker.h`).
- Arayüz: APP_NAME menüsü (Ayarlar, Hakkında, Başlangıç ekranı), ikonlu transport/araçlar, Tap Tempo'lu LCD (sağ tık: ölçü, snap), Tracks + Mixer bölünmüş görünüm, sağ tıkla kanal ekleme (Audio / Instrument / Davul / Aux / Bus), boş proje, iz başlığında ad/renk/yükseklik/otomasyon, Ctrl ile geçici kesme aracı, kısayollar ayarlanabilir (`src/Shortcuts.h`). Zoom: Ctrl+tekerlek, Alt+tekerlek (iz yüksekliği), cetvelde yukarı/aşağı sürükleme; kaydırma çubuğu yok.
- Başlangıç ekranı (`src/StartPage.h`) ve Ayarlar penceresi (`src/Settings.h`: Ses, Genel, Klavye Kısayolları, Plug-in'ler, Görünüm).
- Mixer: Logic tarzı strip, Alt+tekerlekle genişlik, kanal presetleri (`Belgeler/MixDesk/Kanal Presetleri`, `src/ChannelPreset.h`), plug-in pencere başlığında güç ikonu ve otomasyon düğmesi.
- Region: gain ve fade tutamaçları, fade eğrisi menüsü (Linear, Exponential, S-Curve, Logaritmik, Speed Down/Tape Stop, Speed Up), Boşlukları Sil, Transpose knob'u, genişletilmiş menü (Repeat, İze taşı, Marker, kırpma).
- Reverse Reverb: sade pencere, hızlanan/yavaşlayan ritmik gate, modal değil; VST3 penceresi üstte ve açık örnek render'da birebir kullanılır.
- Event FX: "Strip'ten Önce" ve "Strip'ten Sonra" iki ayrı, sınırsız zincir; eski projeler okunur.
- MIDI: Instrument kanalı (VST3 enstrüman, MIDI kanalı, MIDI klavye), MIDI region, Piyano Roll (`src/PianoRoll.h`), dahili Drum Rack + sample tarayıcı + 16 adım sequencer (`src/Midi.h`, `src/StepSeq.h`).
- Self-test (`--selftest`) her parçanın sonucunu yazar: fonts, clips (strip silence, tape stop), engine (crossfade'li insert listesi, Event FX zincirleri, Drum Rack MIDI çalma), project (MIDI ve enstrüman kaydı), reverse (hızlanan gate).
- Linux'ta derlenip self-test'ten geçti; Windows'ta (MSVC) derleme ve elle kontrol GitHub Actions ile yapılacak.

## Derleme

GitHub Actions `build` iş akışı → iki artifact: `<APP_NAME>-<sürüm>-Setup` (Inno Setup kurulum sihirbazı: Başlat menüsü ve masaüstü kısayolu, kaldırma; `installer/setup.iss`) ve `<APP_NAME>-<sürüm>-portable` (tek exe). İkon yer tutucusu: `resources/icon.png` / `icon.ico`.

Yerel: `cmake -B build -A x64 && cmake --build build --config Release`
