# MixDesk tasarım şartnamesi

## Renkler (`src/Doc.h`, `theme`)
| Ad | Hex |
|---|---|
| bg | #1B2027 |
| panel | #222933 |
| slot | #343E4C |
| kenar | #0D1014 |
| kuyu | #11151A |
| text / dim | #DDE3EA / #8591A0 |
| accent, solo | #F0A030 |
| signal | #23877F |
| mute | #4FB8D8 |
| rec, clip | #E0485A |

## Ölçüler (px)
- Strip 80, etiket sütunu 56, slot 13.
- Fader tutamacı 22×26, yol 4. Meter 2×5, segment 2 + 1 boşluk. Pan 30.
- Köşe: buton 5, slot ve kutu 4. Kenar 1.
- Yazı: buton 11, dB 10, etiket 8.5, pan değeri 8.

## Durumlar
- Hover: %15 açık. Basılı: %20 koyu. Pasif: %50 saydam. Aktif: durum rengi, koyu yazı.
- Meter: -12 dB altı #2FC4B2, -3 dB'ye kadar accent, üstü rec.
