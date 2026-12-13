# MixDesk

Windows için kişisel, miks odaklı DAW (C++ / JUCE).

**Şu anki faz: 6**
- Tracks zaman çizelgesi: kanal başına iz, region sürükle/kes (S, Cut aracı)/taşı/kopyala (Ctrl+sürükle, Ctrl+C/V/D), ses dosyası sürükle-bırak.
- Zoom (Ctrl+tekerlek), snap-to-grid, tempo, ölçü, metronom; fader/pan/plugin parametresi otomasyonu (Off/Read/Touch/Latch/Write, çizgi ve Shift+sürükle eğri çizimi).
- Ses kartı girişinden kayıt: kanalda **R** (kayda hazırla), **Rec** veya `R` tuşu; take'ler region olarak izine düşer.

## Derleme

GitHub Actions `build` iş akışı → `MixDesk-windows` artifact.

Yerel: `cmake -B build -A x64 && cmake --build build --config Release`
