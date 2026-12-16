# Maşallah Studio — YAPILACAKLAR (2. tur şartnamesi)

Kurallar: bölümler sırayla; her bölüm bitince kod derlenebilir/tutarlı, kutu işaretlenir, sonraki bölüme geçilir.
Yarım kalan bölümde hangi maddede kalındığı "Durum notu"na yazılır. Devamda önce bu dosya ve kod okunur, bitmiş iş tekrar yapılmaz.
(1. tur — MixDesk adıyla yapılan 0-10 bölümleri — en altta "Önceki tur" başlığında arşivde.)

## Çalışma kuralları
- [x] APP_NAME = "Maşallah Studio" (CMakeLists tek yer → build/generated/AppConfig.h, build/appinfo.txt; exe/Setup dosya adı ASCII "Masallah Studio"; ayarlar eski MixDesk klasöründen taşınır)
- [x] Logo: ICON_BIG → JUCE çok boyutlu .ico (exe + Setup), pencere ikonu, menü çubuğu, başlangıç ekranı, Hakkında penceresi (src/About.h), Setup sihirbaz resimleri (tools/installer-images.ps1) — oran korunur, yüksek DPI net

## Bölüm 1: Çökme ve kasma (EN ÖNCELİKLİ) ✅
- [x] 1.1 Crash handler (SEH + yakalanmamış istisna) → %APPDATA%/<APP_NAME>/crash.log: yığın izi + son işlem
- [x] 1.2 Plugin ekleme / enstrüman yükleme güvenli: null kontrolleri, try/catch + SEH sarmalayıcı, asenkron, hata → slot boş + bildirim; Instrument akışı gözden geçirildi, çökme sebebi düzeltildi
- [x] 1.3 Ayarlar > Plugin'ler > "Plugin'leri korumalı çalıştır" (varsayılan açık); plugin çökerse DAW ayakta, plugin kapatılır, "plugin yanıt vermiyor" uyarısı
- [x] 1.4 Kasma: ses thread'inde ayırma/kilit/dosya yok; graph değişikliği bloklamaz; kısmi yeniden çizim; önbellekli statik parçalar; mikser boyutlandırmada ağır çizim ertelenir; meter 30-60 fps; OpenGL yok/doğru; plugin ekle/kaldır/bypass tık yok
- [x] 1.5 Kendi kendine gözden geçirme (plugin ekle/kaldır/bypass, enstrüman yükle, proje aç/kapat, mikser boyutlandır)

## Bölüm 2: Görsel dil ve yazı tipi ✅
- [x] 2.1 SF Pro (referans/fontlar) BinaryData; Fonts: Light/Regular/Medium/Semibold; hiçbir yerde JUCE varsayılan fontu yok; tabular rakam
- [x] 2.2 Grafit palet, ince degrade, 1 px iç ışık, gölge, tutarlı yarıçap, 4/8 px boşluk, yüksek DPI net
- [x] 2.3 Cam/akrilik menüler, tooltip'ler, plugin seçici (DWM acrylic/mica, yoksa taklit), 150 ms açılış animasyonu
- [x] 2.4 LCD tamamen vektör, keskin tabular rakamlar
- [x] 2.5 Tüm ikonlar vektör Path, tutarlı çizgi

## Bölüm 3: Başlangıç ekranı ve ayarlar ✅
- [x] 3.1 Başlangıç ekranı: solda logo+ad, ortada Yeni Proje / Proje Aç kartları, sağda son projeler, altta sürüm; şablonlar yalnız "Boş proje" + "Beat"
- [x] 3.2 Ayarlar: Ses, Genel, Plugin'ler, Klavye Kısayolları, Görünüm, Sesli Komut, Dosyalar/Kütüphane
- [x] 3.3 Tüm arayüz Türkçe (isteğe bağlı İngilizce)

## Bölüm 4: Mikser (Logic düzeni) ✅
- [x] 4.1 Strip yerleşimi (Setting, EQ eğrisi, Input, Audio FX, Sends, Output, Group, Automation, pan, dB, fader+meter, M/S/I/R, renk çubuğu, ad)
- [x] 4.2 Fader / meter (peak hold, L/R) / pan / buton durumları; ad çift tık, renk her iki görünümde
- [x] 4.3 Boş alan ve kanal başlığı sağ tık menüleri; kanal preset (ad sorar, tam zincir)
- [x] 4.4 Strip boyutu akıcı; Tracks + Mixer alt dock
- [x] 4.5 Master aynı kalitede
- [x] 4.6 Plugin / Channel EQ pencere üst çubuğu
- [x] 4.7 Plugin seçici (arama, üretici/plugin sütunları, WaveShell 500+, arka plan tarama, önbellek, ilerleme)

## Bölüm 5: Tracks, region düzenleme, çoklu seçim ✅
- [x] 5.1 Şık region çizimi
- [x] 5.2 Çoklu seçim: fade/gain/menü işlemleri tüm seçili region'lara
- [x] 5.3 Gain tutamacı + fade tutamaçları + fade eğri menüsü
- [x] 5.4 Kapsamlı region menüsü (Logic/Studio One karşılaştırması)
- [x] 5.5 Boşlukları Sil penceresi
- [x] 5.6 Transpose penceresi
- [x] 5.7 Zoom/gezinme

## Bölüm 6: Ritmik Gate ve Reverse Reverb ✅
- [x] 6.1 Region > "Ritmik Gate..." (aynı motor, BPM senkron, önizleme, çoklu, non-destructive, Undo)
- [x] 6.2 Reverse Reverb sade pencere; VST3 Edit modal olmayan

## Bölüm 7: BPM ve Key analizi ✅
- [x] 7.1 Onset/spektral akı + autocorrelation + beat tracking, yarı/çift tempo
- [x] 7.2 Chroma + Krumhansl-Schmuckler, majör/minör, relative
- [x] 7.3 Sonuç penceresi (güven %, alternatifler, projeye uygula, tap/metronom doğrulama), region etiketi

## Bölüm 8: Enstrüman, piyano roll, beat ✅
- [x] 8.1 Instrument kanalı stabil, MIDI giriş/klavye
- [x] 8.2 Piyano roll (klavye sesli, çoklu seçim, velocity, quantize, ölçek vurgusu…)
- [x] 8.3 FL tarzı sample tarayıcı + step sequencer (16/32, fill, swing, velocity); "Davul kanalı ekle"
- [x] 8.4 Test edilebilir, çökmesiz

## Bölüm 9: Sesli komut ✅
- [x] 9.1 Üst çubuk mikrofon; çevrimdışı tanıma (Türkçe)
- [x] 9.2 Tetikleme kelimesi "Maşallah", sabit sözlük, bas-konuş, bildirim + ses ipucu
- [x] 9.3 Komutlar (kayıt, oynat, durdur, başa dön, son kaydı sil, X sn geri/ileri, geri al+kaydet, metronom, ses, sustur, Undo), Türkçe sayılar
- [x] 9.4 Ayrı giriş akışı, kayıt bozulmaz
- [x] 9.5 Ayarlar > Sesli Komut

## Bölüm 10: Export ✅
- [x] 10.1 "Bounce" → "Export"; sade pencere
- [x] 10.2 WAV/FLAC/MP3/OGG/AAC-M4A/MP4
- [x] 10.3 MP4: görsel + yazı, 1080p/720p, H.264+AAC, ffmpeg pakete dahil
- [x] 10.4 İlerleme ve bildirim

## Bölüm 11: Kurulum ✅
- [x] Inno Setup + portable, ffmpeg + ses modeli dahil, artifact, temiz uyarılar

## Bölüm 12: Son kontrol ✅
- [x] Font/hizalama/bitmap/JUCE görünümü/Türkçe taraması, çökme taraması, README + bu dosya
- [x] İsteğe bağlı İngilizce dil seçeneği

## Durum notu
- 2026-12-15: 2. tur başladı. Kod Claude'un çalışma alanında (Linux, JUCE 8.0.11) derlenip test edilip klasöre yazılıyor; Windows dalları MinGW sözdizimi kontrolünden geçiyor, asıl Windows derlemesi GitHub Actions'ta.
- Bölüm 1 notları:
  - crash.log: %APPDATA%/Maşallah Studio/crash.log (+ crash.dmp). Ayarlar > Plug-in'ler > "crash.log'u göster". Bir sonraki açılışta bildirim çıkar. Test: `"Masallah Studio.exe" --crashtest`. .pdb exe'nin yanında olduğunda fonksiyon adları/satırlar görünür.
  - Korumalı mod (src/Sandbox.h): her VST3 ayrı işlemde (aynı exe, --mssandbox). Paylasımlı bellek + olaylarla ses, parametre (otomasyon dahil), state, latency, program, editör (Windows'ta pencere bizim çerçevemize gömülür). Çökme ~0,1 sn'de, donma 4 sn'de algılanır; slot kuru sinyale döner, bildirim çıkar. `MS_TEST_VST3=<test.vst3> --selftest` uçtan uca test eder (Linux'ta geçti).
  - Korumalı mod kapalıyken: plug-in oluşturma/hazırlama/state/editör SEH + try/catch içinde; çökerse slot boş kalır, bildirim çıkar.
  - Instrument akışı: eski enstrümanlar hiç kapatılmıyordu (sınırsız birikim) → 3 sn sonra güvenle kapatılıyor; pencere yükleme geri çağırmasından sonra açılıyor. Asıl çökme nedeni gerçek plug-in'le crash.log'dan doğrulanmalı.
  - Mikser: arka plan önbelleği fiziksel piksel boyutunda (125-200 % net); boyutlandırma sırasında eski görüntü gerilir, durunca bir kez yeniden çizilir.
  - Fontlar: referans/ içinde Regular, Medium, Light-Italic, Semibold-Italic var; düz Light ve Semibold dosyaları yok (en yakın ağırlık kullanılıyor). referans/fontlar klasörüne eklenirse otomatik gömülür.
- Bölüm 2 notları: LCD bulanıklığının sebebi mantıksal piksel boyutunda önbellekti → fiziksel çözünürlükte (rakamlar zaten vektör). Menüler/tooltip/plug-in seçici kutusu: Look.h drawGlass (yarı saydam degrade, üst ışık çizgisi, 8 px yarıçap, gölge), menü öğesi yuvarlak vurgu + ikon/tik sütunu + sağda soluk kısayol, 150 ms açılış solması. Gerçek DWM akrilik için Platform.cpp backdrop::enableAcrylic hazır ama menülerde kullanılmıyor (JUCE katmanlı pencerelerde siyah zemin riski) — ileride pencerelerde denenebilir. Fontlar zaten tek merkezden (Fonts.h + LookAndFeel), ikonlar Path.
- Bölüm 3 notları: StartPage.h yeniden yazıldı (solda logo+ad, ortada Yeni Proje / Proje Aç kartları + Boş proje / Beat seçimi, sağda son projeler, altta sürüm; diğer şablonlar kaldırıldı). Ayarlar: sıra Ses, Genel, Plug-in'ler, Klavye Kısayolları, Görünüm, Sesli Komut (yeni), Dosyalar / Kütüphane (yeni: sample klasörleri, kayıt klasörü, preset klasörü); uzun sayfalar kaydırılır. Sesli Komut sayfasının ayarları Prefs'te (voiceEnabled/Wake/Mic/Sensitivity/Ptt) — tanıyıcı Bölüm 9'da. Kalan İngilizce menü/uyarı metinleri Türkçeleştirildi; DAW terimleri (Mixer, Snap, Bypass, Pre/Post Fader, Fade, Send) bilerek korundu. İngilizce dil seçeneği eklenmedi (isteğe bağlıydı). Region menüsü Bölüm 5'te, "Bounce" Bölüm 10'da değişecek.
- Parça A (Bölüm 4-6), 2026-12-15:
  - Önceki bölümlerden eksik: dosya/klasör/exe adları ASCII yapıldı → `MasallahStudio` (exe, Setup, %APPDATA%\MasallahStudio, Belgeler\MasallahStudio; APP_DIR sabiti, CMake'ten). Eski "Maşallah Studio" ve "MixDesk" ayar klasörleri ilk açılışta kopyalanır.
  - Bölüm 4: mikser 1. turdan Logic düzenindeydi (Setting, EQ eğrisi, Input, sınırsız FX, tek boş send slotu, Output, Group, Automation, pan, dB, fader+segmentli meter+peak hold, renk/ad, preset, Alt+tekerlek, alt dock, Master, plug-in üst çubuğu, WaveShell'li seçici). Eklenen: I (giriş dinleme) butonu + motor desteği, M S I R bitişik çubuk (dar strip'e sığıyor), Windows 11 plug-in pencerelerinde yuvarlak koyu çerçeve (backdrop::roundCorners).
  - Bölüm 5: gain/fade sürüklemesi seçili tüm region'lara (tek Undo); menü işlemleri zaten tüm seçime uygulanıyordu. Tutamaclar: fade = yuvarlak nokta, gain = hap, sürüklerken gain çizgisi. Menüye eklendi: "Aradaki boşlukları kapat" (Logic "remove gaps"), "Ritmik Gate…", "Export in Place (Bounce in Place)". Boşlukları Sil, Transpose, zoom 1. turdan hazır.
  - Bölüm 6: src/GateDialog.h — Reverse Reverb'ün gateEnvelope/gateRampEnvelope'u; nota/Hz, başlangıç/bitiş hızı, derinlik, BPM (projeden, elle de), dalga formu + gate çizgisi, Preview, Uygula; Gelişmiş: şekil, açık oran, 16 adım. Uygula yeni dosyaya yazar (orijinale dokunmaz), tüm seçime, tek Undo. Reverse Reverb penceresi 1. turdan sade ve VST Edit modal değil.
- Parça B (Bölüm 7-9), 2026-12-16:
  - Bölüm 7: src/Analysis.h (algoritmalar + sentetik testler) ve src/AnalysisDialog.h (pencere). Region sağ tık > "BPM ve Key Bul…". Tempo: log spektral akı onset eğrisi → autocorrelation adayları (×1, ½, 2, ⅔, 1,5) → ızgara puanı + 120 BPM çevresinde log-normal öncül → 0,01 BPM'e incelenir; yarı/çift tempo kararı alçak bantta (<180 Hz) vuruş enerjisine göre. Key: harmonik belirginlikli chroma (8192 FFT, üst harmonikler bastırılır) × Krumhansl-Schmuckler 24 profil; relative tonalite alternatif olarak gösterilir. Güven %'si düşükse pencere açıkça uyarır. Pencere: ondalıklı BPM (elle düzeltme), tonalite listesi, alternatif butonları, Tap, "Metronomla dinle", "Etiketi güncelle", "Projeye uygula". Region başlığında "128 BPM · F# min" etiketi (projeye kaydedilir). `--selftest`: 5 tempo (72-174 BPM, 140,25 dahil) ve 5 tonalite sentetik sinyalle doğru.
  - Bölüm 8: Instrument akışı Parça A/Bölüm 1'deki haliyle gözden geçirildi (asenkron yükleme, hata → bildirim, eski enstrüman 3 sn sonra kapanır, korumalı mod); MIDI giriş + ekran klavyesi 1. turdan. Piyano roll'a ölçek vurgusu (12 kök × Majör/Minör/Harmonik minör/Dorian/Pentatonik minör), her tuşta nota adı, Loop eklendi (çizim/taşıma/boy/silme/kopyala-yapıştır/çoklu seçim/velocity şeridi/quantize/snap/zoom zaten vardı). Ana pencerenin solunda FL Studio tarzı Tarayıcı paneli (src/Library.h): Ayarlar > Dosyalar'daki kütüphane klasörleri ağaç olarak, Favoriler (yıldız), arama (dosya/kit/klasör adı; diskte önbellekli dizin, arka planda tazelenir), tıkla/ok tuşu = dinle, sürükle-bırak → kanala (yeni region) veya step sequencer satırına (pad sample'ı). Üst çubuktaki klasör ikonu paneli açar/kapatır. Step sequencer: 16/32 adım butonları, swing (0-75 %), adım velocity (tekerlek veya sağ tık menüsü), fill (her adım / 2'de 1 / 4'te 1 / offbeat / 8'de 1). "Davul kanalı ekle (Beat: Drum Rack + step sequencer)" boş alan menülerinde en üstte, renkli. Testler (src/BeatTests.h, `--selftest` "beat"): davul kanalı, sample atama, adım/fill/velocity/swing/32 adım, desen çalınınca kick'in duyulması, piyano roll'da fareyle nota çizimi, tarayıcı dizini + arama + sürükleme verisi — hepsi geçti.
  - Bölüm 9: src/Voice.h + src/VoiceFiles.h. Tanıma: Vosk (libvosk çalışma anında yüklenir, bağımlılık yok; dll::load Platform.cpp'de, Windows'ta yanındaki runtime DLL'leri de bulunur) + vosk-model-small-tr-0.3. Arama sırası: exe yanındaki voice\, sonra %APPDATA%\MasallahStudio\voice. build.yml ikisini indirip voice\ klasörüne koyar (Setup ve portable'a girer; indirme başarısız olursa build durmaz). Ayarlar > Sesli Komut: durum satırı + "Türkçe modeli indir". Tanıyıcıya sabit sözlük (grammar) verilir: tetikleme kelimesi, komut kelimeleri, Türkçe sayılar; geri kalan her şey [unk]. Komut yalnız tetikleme kelimesinden sonra (ya da kelimeden sonraki 4 sn içinde) sayılır; bas-konuşta (F9 ya da mikrofon butonu basılı) kelime gerekmez. Tetikleme kelimesi duyulunca yükselen bip + "Dinliyorum…", komut yapılınca alçalan bip + bildirim. Mikrofon ayrı AudioDeviceManager'da (Windows Audio, paylaşımlı mod) yalnız okunur, 16 kHz'e düşürülür, tanıma ayrı iş parçacığında; DAW'ın kayıt aygıtına dokunulmaz. Duyarlılık = giriş kazancı (−18..+18 dB). "Son kaydı sil" son kayıtta oluşan region'ları siler (Undo ile geri gelir); "sesi kıs/aç" Master ±3 dB; "kanalı sustur" seçili izi susturur. `--selftest` "voice": 19 cümle (rakam ve sözcük sayılar, "iki buçuk", "bir dakika", wake word yokken komut yok) geçti.
  - Doğrulanamayan: gerçek mikrofonla tanıma doğruluğu (çalışma alanında ses girişi ve alphacephei.com erişimi yok). libvosk'un yüklenmesi ve sembolleri Linux'ta denendi; komut ayrıştırma testli. İlk Windows derlemesinde Ayarlar > Sesli Komut'ta "hazır / hazır" görünmeli; "Maşallah, oynat" ile denenmeli.
- Parça C (Bölüm 10-12), 2026-12-16:
  - Bölüm 10: src/Export.h. Dosya > Export… (Ctrl+E): dosya adı, konum (hatırlanır), format (WAV 16/24/32 float, FLAC 16/24, MP3, OGG, AAC/M4A, MP4), kalite (kbps / OGG kalite), örnekleme hızı, aralık (tüm proje / seçili region'lar / Cycle) + kuyruk, normalize (−0,1 dB; kayıplıda −1 dB), TPDF dither. İki geçiş: önce 32-bit float geçici WAV + tepe ölçümü, sonra kazanç/dither + JUCE yazıcısı ya da ffmpeg (libmp3lame, aac, libx264). MP4: görsel (arkada bulanık, önde tam), isteğe bağlı şarkı adı + alt yazı (SF Pro, üst/orta/alt, boyut, 6 renk), canlı önizleme, 1080p/720p, H.264 + AAC. Pencerede ilerleme çubuğu + aşama, bitince bildirim ve dosya klasörde gösterilir; Vazgeç işi durdurur. Cycle (Logic gibi) eklendi: cetvelin üst şeridinde sürükle = aralık, tıkla = aç/kapat; transport'ta Cycle butonu; Shift+C; region menüsünde "Cycle'ı seçime ayarla"; projeye kaydedilir; çalarken örnek doğruluğunda başa döner. Bounce kelimesi her yerde Export oldu. `--selftest` "export": 9 format (ffmpeg varsa) geçti.
  - Bölüm 11: build.yml: derleme → Vosk + Türkçe model (voice\) → ffmpeg (BtbN statik GPL win64, ffmpeg\ffmpeg.exe + LICENSE.txt) → --selftest (export testi ffmpeg ile MP3/M4A/MP4'ü de dener) → pencere testi → crash.log testi → Inno Setup → portable klasör (exe, pdb, voice, ffmpeg) → iki artifact ("MasallahStudio x.y.z Setup", "… portable"). İndirmeler başarısız olursa derleme durmaz (o özellikler kurulu pakette eksik kalır, uygulama bunu söyler). setup.iss: sihirbaz (Türkçe/İngilizce, logo resimleri), Başlat menüsü + masaüstü kısayolu (seçili), kaldırma (Programlar ve Özellikler'de APP_NAME + sürüm, ikon), voice\ ve ffmpeg\ klasörleri, kaldırırken boş klasörler silinir. Uyarılar: JUCE 8'de kaldırılacak createWriterFor yerine options API (src/AudioIo.h writerFor), gölgeleyen değişken adları (Inserts, Library, Mixer, RegionOps) ve kullanılmayan değişken düzeltildi; GCC'de kalan yalnız -Wfloat-equal / -Wswitch-enum (MSVC'de yok).
  - Bölüm 12: Yazı tipi taraması: tüm metin Fonts (SF Pro) üzerinden, doğrudan juce::Font kalmadı. Varsayılan JUCE görünümü: mesaj kutuları (AlertWindow) artık cam panel + küçük vektör rozet (i / ! / ?), 30 px butonlar. Çevrilmemiş yerler: region diyalogları (Rename, Gain, Fade, Time Stretch, Proje temposuna uydur), otomasyon şeridi ipucu, plug-in seçici butonları, ayar sayfa başlıkları, Cancel → Vazgeç. İngilizce: Ayarlar > Genel > Dil (Türkçe / English), yeniden başlatınca; src/Lang.h ~480 metnin İngilizcesi, tr() bakar (tabloda olmayan metin Türkçe kalır). Çökme taraması: Export işinin sonuç geri çağırması silinmiş nesneye erişebiliyordu (pencere kapanırken) → kopya ile düzeltildi; sesli komut iş parçacıkları prefs okumuyor (kopyalar), tarayıcı dizinleyici yıkımda durdurulup bekleniyor, Mixer kapanırken açık Export penceresi motor gitmeden kapatılıyor. --selftest: fonts, clips, engine, project, reverse, analysis, beat, voice, export hepsi geçti; MinGW ile Windows dalları sözdizimi kontrolünden geçti.
  - Doğrulanamayanlar (Windows'ta elle denenmeli): gerçek MSVC derleme uyarıları, gerçek mikrofonla sesli komut, gerçek VST3/ASIO, Setup sihirbazı.
- Tüm bölümler (1-12) bitti.

---
## Önceki tur (MixDesk, 2026-12-14, hepsi bitti)
Bölüm 0 font sistemi, 1 performans (asenkron plugin yükleme, bypass crossfade, kilitsiz insert takası), 2 plugin tarama (WaveShell, önbellek, PluginPicker), 3 genel arayüz, 4 açılış/ayarlar, 5 mixer, 6 region düzenleme, 7 reverse reverb, 8 Event FX, 9 enstrüman/beat, 10 kurulum. Linux'ta derlendi, `--selftest` geçti. Gerçek VST3/ASIO/MIDI elle denenmedi.
