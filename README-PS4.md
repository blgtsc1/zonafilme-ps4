# ZonaFilme PS4 (Homebrew 1080p • GoldHEN)

Aplicație nativă PlayStation 4 (C++17 / OpenOrbis PS4 Toolchain + PacBrew portlibs) pentru platforma de filme și seriale online **ZonaFilme** (`https://zonafilme.com`).

## Identitate Pachet `.pkg`
- **Nume aplicație:** `ZonaFilme PS4`
- **TITLE_ID:** `ZNFL00001` (poate fi instalată simultan cu alte aplicații homebrew)
- **CONTENT_ID:** `IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW`
- **Versiune:** `01.00` (`1.0.0`)
- **Date persistente pe PS4:** `/data/zonafilme/` (`favorites.json`, `history.json`, `settings.json`, `cache/`)

## Cerințe Compilare
1. **OpenOrbis PS4 Toolchain** + **PacBrew portlibs** (`SDL2`, `SDL2_ttf`, `SDL2_image`, `FFmpeg`, `libcurl`, `mbedtls`, `zlib`, `libsamplerate`).
2. **LLVM / Clang + ld.lld** (suport `--target=x86_64-pc-freebsd12-elf`).
3. **Python 3 + Pillow** (`pip install Pillow`) pentru generarea `icon0.png`, `pic0.png`, `param.sfo` și `pkg.gp4`.
4. Fonturi cu diacritice românești (`ă â î ș ț Ă Â Î Ș Ț`): scriptul `scripts/generate_assets.py` le copiază automat din sistem în `pkg/assets/font.ttf` și `pkg/assets/font_bold.ttf` (sau poți pune fonturile tale preferate, ex. `DejaVuSans.ttf` / `SegoeUI.ttf`) și descarcă `pkg/assets/cacert.pem`.

## Compilare pe Windows (PowerShell)
Asigură-te că OpenOrbis toolchain se află în `.\.toolchain`, `D:\ps4\ps4\.toolchain` sau în variabila `$env:OO_PS4_TOOLCHAIN`, apoi rulează:

```powershell
.\build-ps4.ps1
```

Rezultatul final este `ZonaFilme-PS4.pkg` în rădăcina proiectului.

## Compilare pe Linux / Docker
```bash
export OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain
make pkg
```

## Instalare pe PS4 (GoldHEN)
1. Formatează un stick USB în **exFAT**.
2. Copiază fișierul **`ZonaFilme-PS4.pkg`** în rădăcina stick-ului USB.
3. Conectează stick-ul la PS4 cu **GoldHEN** activ.
4. Accesează **GoldHEN → Package Installer** (sau **Settings → ★ Debug Settings → Game → Package Installer**).
5. Selectează **`ZonaFilme-PS4.pkg`** și confirmă instalarea.
6. Pornește **ZonaFilme PS4** direct din ecranul principal PS4.

## Control DualShock 4
| Context | Buton | Acțiune |
|---|---|---|
| Meniuri | `D-Pad` / `Left Stick` | Navigare cu auto-repeat |
| Meniuri | `X (Cross)` | Selectare / Detalii / Redă |
| Meniuri | `O (Circle)` | Înapoi / Deschide sidebar |
| Meniuri | `□ (Square)` | Adaugă / elimină din Favorite |
| Meniuri | `△ (Triangle)` | Reîncarcă catalogul live `zonafilme.com` |
| Meniuri | `L1 / R1` | Schimbă filtrul de gen sau sezonul |
| Meniuri | `L2 / R2` | Salt rapid pagină sus / jos |
| Player | `X (Cross)` | Play / Pauză |
| Player | `O (Circle)` | Ascunde OSD (dacă e vizibil) sau ieșire |
| Player | `L1 / R1` | Derulare `-15s` / `+15s` |
| Player | `L2 / R2` | Derulare `-60s` / `+60s` |
| Player | `D-Pad Stânga / Dreapta` | Sync subtitrare `±0.5s` (OSD activ) sau derulare `±10s` |
| Player | `△ (Triangle)` | Subtitrări Pornit/Oprit + mărime (Mic/Mediu/Mare) |
| Player | `□ (Square)` | Comutare live `Direct` ↔ `Proxy HLS` |
| Player | `Options` | Afișează / ascunde OSD + detalii stream |
