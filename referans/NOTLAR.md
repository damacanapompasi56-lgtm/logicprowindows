# Referans notları

Kaynak: `referans/*.jpg` (7 ekran görüntüsü: Logic Pro mikser, ana pencere, düzenleme/zaman çizgisi, Live Loops, Piano Roll, Step Sequencer, Settings). Hepsi telefon ekran görüntüsü, düşük çözünürlük (ekran içi ~990 px genişlik); px ve hex değerleri görüntüden okunan oranlar + Logic Pro 10.x / Studio One 6'nın bilinen düzenidir.

**Amaç:** Maşallah Studio, bu ekranların düzeninden ve cilasından ilham alan, profesyonel DAW kalitesinde, kendi çizdiğimiz bir arayüze sahip olacak. Bağlayıcı ölçü ve renkler `TASARIM.md`'dedir; bu dosya yalnız referansta görülenleri kaydeder.

## Ekranlar ve nerede kullanıldı

| Dosya | Ekran | Bizdeki karşılığı |
|---|---|---|
| mixer.jpg | Mixer (Single/Tracks/All, tip butonları, strip'ler) | Mikser strip'i (`Mixer.h` Strip), etiket sütunu |
| anapencerefalan.jpg | Ana pencere: control bar, Inspector, Tracks, Editor | Kontrol çubuğu + LCD, Tracks, alt düzenleyici |
| düzenlemevezamançizgisi.jpg | Arrange: track header, ruler, playhead, region | İz başlıkları, cetvel, playhead, region |
| liveloopsekranı.jpg | Live Loops hücre ızgarası | (yok) |
| pianoroll.jpg | Piano Roll | `PianoRoll.h` |
| stepsequencer.jpg | Step Sequencer | `StepSeq.h` |
| settingsfalan.jpg | Settings (ikonlu sekmeler + alt sekmeler) | Ayarlar penceresi (`Settings.h`) |

## Genel gözlemler
- Koyu nötr gri, mavi vurgu. Zemin ≈ `#262626`, paneller ≈ `#2D2D2D`, kontrol çubuğu degradeli ≈ `#3A3A3A → #2C2C2C`.
- Kenar: 1 px koyu (≈ `#141414`) + üstte 1 px açık ışık (kabartma).
- Metin ≈ `#D2D2D2`, soluk ≈ `#8A8A8A`, mavi ≈ `#3B8BE8`.
- Seçili buton mavi degrade (≈ `#2F78D6 → #1F62BB`), beyaz yazı; normal buton gri degrade, ince koyu kenar, üstte iç ışık.

## Mixer (mixer.jpg)
- Strip sırası: Setting, Gain Reduction / EQ, MIDI FX, Input, Audio FX, Sends, Output, Group, Automation, Track Icon, Pan, VCA, dB, fader + meter, Mute/Solo, Name.
- Strip ≈ 76 px, aralarında 1 px koyu ayırıcı; gövde dikey degrade ≈ `#363636 → #2C2C2C`.
- Dolu insert/send mavi; "Read" otomasyonu yeşil yazı, koyu yeşil zemin.
- Pan: koyu yuvarlak düğme, üstte renkli yay, altında değer.
- dB: iki küçük koyu kutu (fader değeri | tepe; tepe yeşil, kırpınca kırmızı).
- Fader oluğu dar ve koyu; kapak metalik, ortada koyu çizgi. Meter iki ince çubuk, segmentli.
- İsim plakası kanal tipinin renginde: Audio mavi, Instrument yeşil, Aux sarı, Bus/Output macenta, Master mor.

## Ana pencere / Arrange
- Control bar ≈ 40 px; ortada transport ve LCD (koyu kuyu, beyaz rakamlar, küçük başlıklar), solda görünüm butonları, sağda düzenleme butonları.
- Track header: numara, ikon, M S R I, isim, mini fader; satır ≈ 28 px.
- Region: iz renginde dolgu, üstte isim şeridi; seçili daha parlak. Cetvelde bar numaraları; playhead ince çizgi + üst üçgen; marker şeridi.

## Settings
- Üstte ikonlu sekmeler (General, Audio, Recording, MIDI, …), seçili sekme mavi ikon + açık gri kutu; altında ikinci seviye sekmeler; içerik paneli koyu, butonlar gri.
