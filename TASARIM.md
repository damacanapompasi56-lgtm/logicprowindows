# Maşallah Studio — tasarım şartnamesi

**Hedef:** profesyonel DAW kalitesinde, cilalı, tamamen kodla çizilmiş bir arayüz. Düzen Logic Pro (kontrol çubuğu, Inspector'lı Tracks, mikser strip sırası, ayar sekmeleri) ve Studio One'dan (Tracks + Mixer bölünmüş görünüm, başlangıç ekranı, kompakt iz başlıkları) ilham alır. Hiçbir görsel dosya kullanılmaz (logo hariç); her yüzey, ikon ve kontrol vektör olarak bu şartnamedeki değerlerle çizilir.

Kodda tek kaynak: `src/Design.h` (`theme::` renkler, `ui::` ölçüler, `paint::` yardımcı çizimler). Bir değer değişecekse önce bu dosya ve `Design.h` birlikte değişir; ekran kodu sabit hex yazmaz.

## 1. İlkeler

1. **Grafit, nötr ve sakin:** yüzeyler hafif soğuk nötr gri; renk yalnız anlam taşır (seçim mavisi, durum renkleri, kanal renkleri).
2. **Derinlik üç katmanlı:** zemin (en koyu) → panel → yükseltilmiş kontrol. Gömülü alanlar (LCD, değer kutuları, meter, EQ ekranı) zeminden de koyu "kuyu"dur.
3. **Her kenar kabartmalı:** 1 px koyu dış kenar (seam) + içte üstte 1 px açık ışık çizgisi. Gömülü alanlarda tersi: içte üstte koyu gölge, altta açık ışık.
4. **4 px ızgara:** boşluklar 4 / 8 / 12 / 16 / 24; kontrol yükseklikleri 16 / 20 / 24 / 30.
5. **Tek vurgu:** mavi. Aynı ekranda iki farklı "aktif" rengi yalnız durum düğmelerinde (M/S/R/I) olur.
6. **Hareket kısa:** menü/pencere açılışı 150 ms solma; hover anında; meter 30 Hz.

## 2. Renk paleti

### Yüzeyler
| Token | Hex | Kullanım |
|---|---|---|
| `bg` | `#1D1E21` | pencere zemini, Tracks çalışma alanı |
| `lane` / `laneAlt` | `#232428` / `#202125` | iz şeritleri (sıra sıra) |
| `panel` | `#2A2B2F` | iz başlıkları, mikser etiket sütunu, ayar kenar çubuğu |
| `panelHi` | `#313337` | odaklı iz başlığı, panel başlıkları |
| `raisedTop` → `raisedBottom` | `#37393E` → `#2B2D31` | mikser strip gövdesi (dikey degrade) |
| `toolbarTop` → `toolbarBottom` | `#3B3D42` → `#2C2E32` | kontrol çubuğu, cetvel, mikser başlığı |
| `status` | `#232427` | alt durum çubuğu |
| `well` | `#141518` | kuyu: değer kutusu, boş slot, meter zemini |
| `lcdTop` → `lcdBottom` | `#16181C` → `#0D0E11` | LCD |
| `seam` | `#0A0B0D` | 1 px dış kenar, bölücü |
| `hairline` | `#FFFFFF` %7 | üst ışık çizgisi |

### Kontroller
| Token | Hex |
|---|---|
| `controlTop` → `controlBottom` | `#4A4C52` → `#3A3C41` (normal buton) |
| hover | gövde +%8 açık |
| basılı | `#2F3135` düz, üst ışık yok, içte 1 px koyu gölge |
| pasif | tüm katman %45 opak |

### Metin
| Token | Hex | Kullanım |
|---|---|---|
| `text` | `#E8E9EC` | ana metin, değerler |
| `text2` | `#A9ACB2` | ikincil (alt satırlar, etiketler) |
| `dim` | `#72767E` | üçüncül (ölçek rakamları, sütun etiketleri) |
| `onAccent` | `#FFFFFF` | mavi zemin üstü |
| `onLight` | `#16171A` | sarı/turuncu zemin üstü (S, I, M) |

### Vurgu ve durum
| Token | Hex | Not |
|---|---|---|
| `accent` | `#3D8BF2` | seçim, aktif sekme, aktif buton |
| `accentTop` → `accentBottom` | `#4C97F6` → `#2D75DC` | aktif buton/ana kart degradesi |
| `accentText` | `#70AFFF` | koyu zemin üstünde mavi metin/ikon |
| `selection` | `accent` %22 | seçili satır/region dolgusu |
| `play` | `#30C25A` | Çal (aktif), oynatma göstergesi |
| `rec` | `#EE4038` | Kayıt, R (kayda hazır), clip ışığı |
| `solo` | `#F3C330` | S |
| `mute` | `#4AA6EA` | M |
| `inputMon` | `#F2992E` | I |
| `cycle` | `#F0B030` | Cycle bandı, tap |
| `amber` | `#F0A030` | uyarı |
| `autoRead` / `autoTouch` / `autoLatch` / `autoWrite` | `#46C766` / `#E8A13A` / `#A97CF0` / `#E5484D` | otomasyon modları |
| `playhead` | `#FF5A4D` | playhead çizgisi + üçgen |

### Kanal tipleri (isim plakası, iz rengi varsayılanı)
Audio `#3E7FD6` · Instrument `#36A852` · Aux `#D0A92A` · Bus `#C9459A` · Master `#8C63DD`

### Insert slotu
Dolu `#3274D6` → `#255FB6` · bypass `#50535A` → `#3E4146` · boş: `well` + 1 px `seam` · yükleniyor `#3A4250`.

### Meter
Zemin `#0C0D0F` · sönük segment `#1C1E22` · yeşil `#3DD668` (≤ −12 dB) · sarı `#E6CF3A` (−12…−3) · kırmızı `#F0483A` (> −3) · tepe tutma: segment rengi +%25 açık, 1,5 sn.

## 3. Tipografi (SF Pro, exe'ye gömülü)

| Stil | Boyut / ağırlık | Kullanım |
|---|---|---|
| `caption` | 8.5 px Semibold, BÜYÜK HARF, %4 harf aralığı | LCD başlıkları, bölüm başlıkları, sütun etiketleri |
| `micro` | 9 px Regular | dB ölçeği, iz numarası |
| `small` | 10 px Regular / Medium (değer) | strip içi metin, slot adları, M S R I |
| `body` | 12 px Regular | menü, liste, form metni |
| `control` | 12 px Medium | buton metni |
| `heading` | 13 px Semibold | panel başlığı ("Mixer", sayfa içi grup) |
| `title` | 18 px Semibold | ayar sayfa başlığı, kart başlığı |
| `display` | 28 px Semibold | başlangıç ekranı adı |
| `lcdBig` | 26 px Light, sabit hücreli rakam | bar/beat/tempo |
| `lcdSmall` | 15 px Regular, sabit hücreli | saat, ölçü |

Rakamlar her yerde sabit genişlikli hücrede (`Fonts::drawTabular`), değişirken titremez.

## 4. Ölçüler ve köşeler

| Token | px | Kullanım |
|---|---|---|
| `rXs` | 2 | meter, ölçek çizgisi, küçük rozet |
| `rSm` | 3 | slot, M/S/R/I, değer kutusu |
| `rMd` | 5 | buton, açılır kutu, metin alanı |
| `rLg` | 8 | panel, menü, tooltip, LCD |
| `rXl` | 12 | başlangıç ekranı kartları, ayar sekme kutusu |

| Alan | Ölçü |
|---|---|
| Menü çubuğu | 26 |
| Kontrol çubuğu | 52; butonlar 30 yükseklik, grup içi bitişik, gruplar arası 12 |
| Transport butonu | 40 × 30 (ikon 14) ; araç/görünüm butonu 34 × 30 |
| LCD | 380 × 40, köşe 8 |
| Durum çubuğu | 26 |
| Cetvel | 28 (üst 9 px Cycle bandı) |
| İz başlığı | genişlik 210; varsayılan yükseklik 76; renk şeridi 4 px; numara sütunu 24 |
| İz başlığı düğmeleri | 20 × 18, köşe 3, 2 px ara |
| Mikser başlığı | 28 |
| Mikser etiket sütunu | 64 |
| Strip | 84 (64–160, Alt+tekerlek); iç boşluk 4 |
| Slot satırı | 14 (12 + 2 ara) |
| Fader | oluk 4 px; kapak 30 × 16 |
| Meter | 2 × 5 px, segment 2 + 1 boşluk |
| Pan düğmesi | 28 Ø |
| M/S/I/R | strip genişliğine yayılan bitişik çubuk, 18 yükseklik |
| İsim plakası | 18 |
| Ayarlar penceresi | 880 × 620; üst sekme çubuğu 72 (ikon 22 + etiket) |

## 5. Gölge, degrade, kenar

- **Yükseltilmiş kontrol:** dikey degrade `controlTop → controlBottom`; içte üstte 1 px beyaz %10; dışta 1 px `seam`; altında 1 px siyah %35 (y+1).
- **Aktif (mavi) kontrol:** `accentTop → accentBottom`; üst ışık beyaz %22; kenar `#1B4E9A`.
- **Kuyu:** dolgu `well`; içte üst kenarda 1 px siyah %55; altta 1 px beyaz %5.
- **Panel kartı / pencere içi kutu:** dolgu `panel`, kenar `seam`, köşe `rLg`, gölge yok.
- **Yüzen yüzey (menü, tooltip, kütüphane çekmecesi, başlangıç kartı):** gölge siyah %50, yarıçap 18, y +6; cam degrade `#343941F0 → #22262CF4`; üst ışık beyaz %14.
- **Seçim:** dolgu `selection`, kenar `accent` 1 px.
- **Odak halkası:** `accent` %70, 1.5 px, köşe +2.

## 6. Ekranlar

### 6.1 Kontrol çubuğu (üst transport)
Soldan sağa üç bölge, dikeyde ortalı:
1. **Sol:** `Kütüphane` (ikon + yazı), görünüm grubu [Tracks | Mixer], araç grubu [Seçim | Kesme]. Bitişik segmentli gruplar, aktif segment mavi.
2. **Orta:** transport grubu [Başa | Durdur | Çal | Kayıt] + [Cycle | Metronom], sonra LCD, sonra [Hepsini bypass]. Çal aktifken ikon `play` yeşili, Kayıt ikonu her zaman `rec` kırmızısı (aktifken gövde kırmızı). Cycle/Metronom aktifken `accentText` ikon + koyu mavi gövde.
3. **Sağ:** sesli komut (mikrofon).
Zemin `toolbarTop → toolbarBottom`, altta 1 px `seam`, üstte hairline.

**LCD:** kuyu `lcdTop → lcdBottom`, köşe 8, dış kenar `seam`, alt kenarda beyaz %6 ışık. Sütunlar: BAR | BEAT ‖ ZAMAN ‖ TEMPO | ÖLÇÜ; büyük rakamlar `lcdBig`, ikinciller `lcdSmall`, başlıklar `caption` `dim`. Rakam rengi `#E9EDF2`, tempo sürüklenirken `accentText`.

### 6.2 Tracks başlıkları
- Sol kenarda 4 px iz rengi şeridi (tam yükseklik, köşesiz), yanında 24 px numara sütunu (`micro`, `dim`, odaklıda `text`).
- Üst satır (22): kanal tipi ikonu (dalga / klavye / aux), isim (`body`, odaklıda Medium), sağda [M][S][R][I] (20 × 18, köşe 3, 2 px ara) ve otomasyon göster [A].
- Alt satır (geniş izlerde): otomasyon modu hapı + şerit seçici + yatay mini meter (3 px).
- Zemin `panel` (odaklı `panelHi` + solda 2 px `accent` iç çizgi), satırlar arası 1 px `seam`, üstte hairline.
- Çalışma alanında iz şeritleri `lane / laneAlt`, bar çizgileri beyaz %7, vuruş çizgileri %3.

### 6.3 Mikser strip (yukarıdan aşağıya)
Setting · EQ ekranı (kuyu, eğri `#59B8FF`) · Input (instrument: enstrüman adı, yeşil gövde) · Audio FX slotları (solda bypass çubuğu) · Sends · Output · Group · Automation hapı · iz ikonu (kanal rengi daire) · Pan · dB kutuları (değer | tepe) · fader + ölçek + meter · M S I R çubuğu · numara · isim plakası.
- Gövde `raisedTop → raisedBottom`, solda hairline, sağda 1 px `seam`; seçili/odaklı kanal gövdesi +%4 açık.
- Etiket sütunu: `panel`, satır adları `small` `dim` sağa yaslı, satır ortasından ince bölücü yok.
- Başlık çubuğu (28): "Mixer" `heading`, iz/bus sayısı `text2`, sağda daralt/genişlet.
- Master strip sağda sabit, solunda 2 px `seam`.

### 6.4 Ayarlar penceresi
Logic düzeni: üstte ikonlu sekme çubuğu (Ses, Genel, Plug-in'ler, Kısayollar, Görünüm, Sesli Komut, Dosyalar). Sekme 72 × 58: ikon 22 (vektör), altında etiket `small`; seçili sekme `rLg` köşeli `panelHi` kutu, ikon ve etiket `accentText`. Altında sayfa: başlık `title`, gruplar `caption` başlıklı ve `panel` kartı içinde (köşe `rLg`, iç boşluk 16), satırlar "etiket 190 | kontrol".

### 6.5 Başlangıç ekranı
Studio One'dan ilham: tam pencere, zemin `#1A1B1E` + sol üstten mavi %10 radyal ışık.
- **Üst şerit (88):** logo 56, uygulama adı `display`, sürüm `text2`; sağda ses aygıtı durumu ve "Ayarlar" butonu.
- **Sol sütun (360):** "Yeni proje" başlığı + şablon kartları ızgarası (Boş, Beat, Vokal, Miks, Kayıt; 2 sütun, kart 170 × 96, ikon + ad + kısa açıklama; seçili kart mavi kenar, çift tık açar) ve altında büyük mavi "Oluştur" butonu, sonra "Proje aç…" ikincil buton.
- **Sağ alan:** "Son projeler" listesi: satır 64 (küçük iz önizlemesi 120 × 48, ad Medium 14, bilgi satırı `text2`, klasör `dim`); hover satırı beyaz %5.
- Kartlar `panel` + kenar `seam` + köşe `rXl`; hover +%4 açık.

## 7. Durum davranışları
- Hover +%8 açık · basılı `#2F3135` · pasif %45 · seçili mavi.
- Toggle düğmeleri (M S R I A, Cycle, Metronom) kapalıyken normal buton, açıkken durum rengi dolgu + `onLight`/beyaz metin.
- Klavye odağı: `accent` halka (yalnız metin alanları ve listeler).
