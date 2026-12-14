# MixDesk — YAPILACAKLAR

Kurallar: bölümler sırayla; her bölüm bitince kod derlenebilir/tutarlı, kutu işaretlenir, sonraki bölüme geçilir.
Yarım kalan bölümde hangi maddenin bittiği ve nerede kalındığı aşağıya yazılır. Devamda önce bu dosya ve kod okunur.

## Bölüm 0: Yazı tipi sistemi ✅
- [x] SF Pro fontları BinaryData olarak exe'ye gömülü (referans/ klasöründen, CMake `juce_add_binary_data`)
- [x] Dosya adından ağırlık tespiti (Light/Regular/Medium/Semibold, Italic), Text ailesi varsa küçük puntoda Text
- [x] Merkezi `Fonts` sınıfı (light/regular/medium/semibold/semiboldItalic), eksik ağırlıkta en yakına düşme
- [x] Tabular rakam çizimi (sabit genişlikli hücre) LCD ve zaman göstergeleri için
- [x] LookAndFeel varsayılan yazı tipi = SF Pro; arayüzde varsayılan JUCE fontu kalmasın
- [x] `APP_NAME` tek sabit (AppInfo.h), pencere başlığı/menü/dosyalar buradan

## Bölüm 1: Performans ✅
- [x] Plugin yükleme arka planda (asenkron), ses thread'i bloklanmaz
- [x] Bypass geçişi yumuşak (crossfade, tık yok)
- [x] Graph değişikliği sadece değişen kısmı günceller (insert listesi kilitsiz/atomik takas)
- [x] Ses thread'inde bellek ayırma/kilit/gereksiz iş yok; arayüz önbellekli çizim, meter 30-60 fps
- [x] Insert slotları sınırsız (dolu slotun altında yeni boş slot)
- [x] Sol altta Performans paneli (CPU, disk, bellek, gecikme ms); sağ üst CPU yazısı kaldırıldı

## Bölüm 2: Plugin tarama ve menü ✅
- [x] Shell plugin'ler (WaveShell) tek tek listelenir; uzun tarama süresi shell için
- [x] Tarama önbellekli, yeni/değişen dosyalar, arka planda, ilerleme göstergeli
- [x] Plugin seçici panel: üstte arama, solda üreticiler, sağda plugin'ler, yükseklik sınırlı (src/PluginPicker.h)

## Bölüm 3: Genel arayüz yenilemesi ✅
- [x] Grafit tema, degrade/ince kenar/gölge, 4/8 px boşluk, Fonts
- [x] Üst çubukta APP_NAME menüsü (Settings, About)
- [x] "+ Kanal"/"+ Aux" kaldırıldı; Tracks ve Mixer boş alanına sağ tık: Audio/Instrument/Aux/Bus ekle
- [x] Proje boş açılır
- [x] Transport vektör ikonlar (Play/Stop/Record/Metronom), tooltip "Metronom"
- [x] Select/Cut ikonları; ayarlanabilir kısayol (src/Shortcuts.h; ayar sayfası Bölüm 4); Ctrl basılıyken geçici Cut
- [x] Tap Tempo (BPM sağ tık + tap butonu + kısayol); ölçü ve Snap bağlam menüsüne/Settings'e taşındı
- [x] Zoom kaydırıcısı kaldırıldı: Ctrl+tekerlek, Alt+tekerlek (iz yüksekliği), cetvelde sürükle-zoom; kaydırma çubukları kaldırıldı
- [x] Tracks + Mixer bölünmüş görünüm (sürüklenebilir ayraç), tek başına tam ekran
- [x] İz başlığı: çift tık ad, "Audio 1"/"Aux 1" adları, renk paleti, sağ tık menüsü (Yeniden adlandır, Renk, Sil, Çoğalt, Preset), iz yüksekliği
- [x] Otomasyon modu düğmesi iz başlığında ve plugin penceresinde; görsel olarak şık

## Bölüm 4: Açılış ekranı ve ayarlar ✅
- [x] Başlangıç ekranı: Yeni Proje, Proje Aç, son projeler (tarih), şablonlar
- [x] Settings penceresi: Ses / Genel / Klavye Kısayolları / Plugin'ler / Görünüm; sürücü tipi, cihaz, kanallar, örnekleme hızı, buffer (örnek + ms), kontrol paneli, test sesi

## Bölüm 5: Mixer ✅
- [x] Logic tarzı strip çizimi (metalik fader, oluk, dB ölçeği, segmentli meter, pan knob, renkli isim)
- [x] Send: başlangıçta tek boş slot, bağlanınca altında yeni slot
- [x] Strip genişliği ölçeklenebilir (Alt+tekerlek / düğme)
- [x] Kanal Preset kaydet/yükle (kullanıcı klasörü, insert zinciri + ayarlar, send, fader/pan) (src/ChannelPreset.h)
- [x] Plugin/EQ pencere üst çubuğu: güç ikonu bypass, otomasyon modu, preset okları, kapat

## Bölüm 6: Region düzenleme ✅
- [x] Gain tutamacı (üst orta), sürüklerken dB tooltip
- [x] Fade In/Out köşe tutamaçları, gri fade gölgesi, eğri sağ tık: Linear/Exponential/S-Curve/Logaritmik, Speed Down (Tape Stop), Speed Up
- [x] Boşlukları Sil penceresi (eşik knob, min sessizlik, pre/post ms, önizleme işaretleri, Uygula, Undo)
- [x] Region menüsü genişletildi (Repeat, Move to Track, Create Marker, Detect/Strip Silence vb.)
- [x] Transpose penceresi: büyük semiton knob + cent knob + sayı kutusu

## Bölüm 7: Reverse Reverb ✅
- [x] Sade pencere: Süre, Reverb seçimi, Ritmik Gate, Preview, Uygula; Gelişmiş gizli
- [x] Dahili reverb 3 knob (Boyut, Damping, Wet); pre-delay gelişmişte
- [x] Ritmik gate: başlangıç/bitiş hızı + derinlik, hızlanan/yavaşlayan gate, dalga önizlemesi
- [x] VST3 Edit penceresi modal olmayan, üstte, odaklanabilir
- [x] Plugin değişiklikleri Preview ve render'a yansır

## Bölüm 8: Event FX ✅
- [x] Sade, genel stile uygun pencere
- [x] Pre-Strip ve Post-Strip ayrı sınırsız zincirler, her zincirin bypass ikonu
- [x] Tail, state kaydetme, FX rozeti korunur

## Bölüm 9: Enstrüman kanalı ve Beat ✅
- [x] Instrument kanalı (VST3 enstrüman, pencere, MIDI kanalı)
- [x] Piyano Roll (çizme, taşıma, uzatma, silme, velocity, quantize, grid/snap, kopyala/yapıştır, zoom), MIDI region
- [x] Davul kanalı: sample tarayıcı (arama, kit grupları, önizleme), 16 adım sequencer, hızlı fill

## Bölüm 10: Kurulum ✅
- [x] Inno Setup ile Setup.exe (sihirbaz, Başlat/masaüstü kısayolu, kaldırma, sürüm, ikon)
- [x] Artifact: Setup.exe + portable exe; ikon yer tutucusu

## Durum notu
- 2026-12-14: 0-10 arası tüm bölümler bitti. Linux'ta (JUCE 8.0.11, GCC) derlendi, `--selftest` geçti, ekranlar Xvfb'de kontrol edildi.
- Windows/MSVC derlemesi GitHub Actions'ta yapılacak (Setup.exe + portable exe). Gerçek VST3 (Waves dahil), ASIO ve MIDI klavye ile elle deneme henüz yapılmadı.
- Sonraki tur için notlar: Drum Rack ilk sürüm (8 pad, tek örnek/pad); MIDI kaydı yok (yalnız canlı çalma); Event FX değişikliklerinde Undo yok (eskisi gibi).
