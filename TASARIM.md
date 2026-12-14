# MixDesk tasarım şartnamesi

## Renkler (`src/Doc.h`, `theme`)
| Ad | Hex |
|---|---|
| bg | #1B1E22 |
| panel | #262A30 |
| slot | #363B43 |
| kenar (seam) | #0B0D10 |
| kuyu (well) | #111418 |
| text / dim | #E3E7EC / #8B939D |
| accent (seçim, aktif) | #3D8EF0 |
| signal (dolu insert) | #2B6CC4 |
| amber (tempo, uyarı) | #F0A030 |
| solo | #E8C22A |
| mute | #4FB8D8 |
| rec, clip | #E0485A |
| meter | yeşil #3FCF5F (≤ −12 dB), sarı #E6D02A (≤ −3 dB), kırmızı #E8432F |

## Ölçüler (px)
- Boşluk ızgarası 4 / 8 px. Strip 84 (64-160, Alt+tekerlek), etiket sütunu 60, slot 13.
- Fader: oluk 5 px, metalik tutamaç 30×15 (tutamaç çizgileri, koyu orta çizgi). Meter 11 px (2 kanal), segment 2 + 1 boşluk, sönük segmentler koyu. Pan 30.
- Köşe: buton 3-4, slot 3, kutu 3-5, pencere/kart 5-6. Kenar 1 px koyu + üstte 1 px açık ışık.
- Yazı: SF Pro (gömülü). Normal metin Regular, seçili/aktif/değer Medium, başlık ve küçük LCD etiketleri Semibold, LCD rakamları Light; rakamlar sabit hücreli.

## Durumlar
- Hover: %15 açık. Basılı: %20 koyu. Pasif: %50 saydam. Aktif: durum rengi, koyu yazı.
- Meter: -12 dB altı #2FC4B2, -3 dB'ye kadar accent, üstü rec.
