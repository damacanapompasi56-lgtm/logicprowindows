# Maşallah Studio

Windows için kişisel DAW (C++ / JUCE). Pencerede görünen ad `APP_NAME` = "Maşallah Studio"; dosya, klasör ve exe adları ASCII: `MasallahStudio` (CMakeLists.txt'de tek yerden). Eski adı MixDesk; eski projeler ve ayarlar açılır.

## 2. tur (Maşallah Studio)

- **Çökme analizi:** `%APPDATA%\MasallahStudio\crash.log` (+ `crash.dmp`): yığın izi, iş parçacığı, son 32 işlem. Ayarlar > Plug-in'ler > "crash.log'u göster". Test: `MasallahStudio.exe --crashtest`.
- **Korumalı plug-in modu** (Ayarlar > Plug-in'ler, varsayılan açık): her VST3 ayrı işlemde (`src/Sandbox.h`); çökme/donma yalnız o plug-in'i kapatır. `MS_TEST_VST3=<test.vst3> MasallahStudio.exe --selftest` uçtan uca dener.
- **Görsel dil:** cam menüler/tooltip/plug-in seçici, vektör LCD ve ikonlar, yüksek DPI'da net önbellekler, logo (`referans/logo/logo.png`).
- **Başlangıç ekranı ve Ayarlar:** Yeni Proje / Proje Aç kartları, Boş proje / Beat; Ayarlar'da Sesli Komut ve Dosyalar / Kütüphane sayfaları.
- **Mikser:** Logic düzeni; M S I R (I = giriş dinleme), bitişik butonlar; Windows 11'de plug-in pencereleri yuvarlak, koyu çerçeveli.
- **Region:** seçili tüm region'lara aynı anda fade / gain sürükleme (tek Undo); yuvarlak fade, hap şeklinde gain tutamacı, sürüklerken gain çizgisi; menüde "Aradaki boşlukları kapat", "Ritmik Gate…", "Export in Place".
- **Ritmik Gate** (`src/GateDialog.h`): Reverse Reverb'ün gate motoru, başlangıç/bitiş hızı (nota/Hz), derinlik, BPM senkron, önizleme, gelişmiş (şekil, açık oran, 16 adım); seçili tüm region'lara, orijinal dosyaya dokunmadan, Undo ile.
- **BPM ve Key Bul** (region sağ tık, `src/Analysis.h`, `src/AnalysisDialog.h`): spektral akı + autocorrelation ile ondalıklı BPM (yarı/çift tempo kontrolü), chroma + Krumhansl-Schmuckler ile tonalite (relative alternatif); güven %, alternatifler, Tap, metronomla dinle, projeye uygula; region'da "128 BPM · F# min" etiketi.
- **Beat yapımı:** solda FL Studio tarzı **Tarayıcı** paneli (`src/Library.h`; kütüphane klasörleri ağaç olarak, favoriler, dizinli arama, tıkla dinle, sürükle-bırak kanala ya da step sequencer satırına). Step sequencer: 16/32 adım, fill (2'de 1, 4'te 1…), swing, adım velocity. Piyano roll: ölçek vurgusu, nota adları, Loop. Boş alan menüsünde en üstte "Davul kanalı ekle".
- **Sesli komut** (`src/Voice.h`): üst çubuktaki mikrofon açar/kapatır. Çevrimdışı Vosk + küçük Türkçe model (build `voice\` klasörüne koyar; yoksa Ayarlar > Sesli Komut > "Türkçe modeli indir"). "Maşallah, kaydı başlat / durdur", "oynat", "durdur", "başa dön", "son kaydı sil", "15 saniye geri al", "on saniye geri al ve kaydı başlat", "metronomu aç / kapat", "sesi kıs / aç", "kanalı sustur", "geri al". Ayrı giriş akışı (Windows Audio, paylaşımlı); kaydı etkilemez. Bas-konuş: F9 ya da mikrofon butonu basılı.
- `--selftest` artık `analysis`, `beat` (davul kanalı, sample atama, sequencer, piyano roll, tarayıcı) ve `voice` (komut ayrıştırma, Türkçe sayılar) testlerini de çalıştırır.
- **Export** (Dosya > Export…, Ctrl+E; `src/Export.h`): WAV 16/24/32 float, FLAC, MP3, OGG, AAC/M4A ve MP4 video (görsel + şarkı adı, 1080p/720p, H.264 + AAC; ffmpeg kurulumla gelir). Aralık: tüm proje / seçili region'lar / Cycle; normalize, TPDF dither, ilerleme çubuğu ve bildirim.
- **Cycle**: cetvelin üst şeridinde sürükleyerek aralık, tıklayınca aç/kapat; transport'ta Cycle butonu, Shift+C.
- **Kurulum**: GitHub Actions Windows'ta derler, `--selftest` çalıştırır, Inno Setup ile `MasallahStudio x.y.z Setup.exe` (Başlat menüsü + masaüstü kısayolu, kaldırma) ve portable klasör üretir; ikisi de artifact. ffmpeg ve Türkçe ses modeli pakete dahil.
- **Dil**: Ayarlar > Genel > Dil: Türkçe (varsayılan) ya da English (`src/Lang.h`, yeniden başlatınca).
- Mesaj kutuları cam görünümde, küçük vektör rozetle (JUCE'un varsayılan büyük ikonu yok).

İlerleme ve kalan işler: `YAPILACAKLAR.md`.

**Şu anki faz: 12** (aşağıda "Faz 12")
- Proje: JSON (`.mixdesk`): kanallar, fader/pan, ses yolları, plug-in ve durumları, send/routing. **File**: New, Open, Open Recent, Save, Save As (Ctrl+N/O/S, Ctrl+Shift+S).
- Export (Ctrl+E): aşağıdaki "Export" maddesine bakın (eski adı Bounce).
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

- Tracks'te region'a sağ tık: Edit / Audio / Timing bölümleri (`src/RegionOps.h`). Split (playhead/cursor), Join, Copy/Paste/Duplicate, Rename, renk, Mute, Lock, Loop; Reverse, Normalize, Gain, Fade (süre+eğri), Crossfade, Transpose, Time Stretch, Export in Place, New Sample File; Snap, Quantize (transient), BPM'e uydur.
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
