# ZonaFilme PS4 (Homebrew 1080p • GoldHEN)

![Platform](https://img.shields.io/badge/Platform-PlayStation%204%20(GoldHEN)-003791?style=flat-square&logo=playstation)
![Stack](https://img.shields.io/badge/C%2B%2B17-OpenOrbis%20%2B%20SDL2%20%2B%20FFmpeg-E50914?style=flat-square)
![Title ID](https://img.shields.io/badge/TITLE__ID-ZNFL00001-F5C518?style=flat-square)
![License](https://img.shields.io/badge/License-MIT-green?style=flat-square)

Aplicație homebrew nativă **PlayStation 4** (`C++17`, **OpenOrbis PS4 Toolchain**, **SDL2 / OpenGL ES 2.0**, **FFmpeg**, **mbedTLS**) sincronizată live cu platforma [**zonafilme.com**](https://zonafilme.com).

> **English summary:** Native PS4 (GoldHEN) 1080p streaming client for [zonafilme.com](https://zonafilme.com), built with C++17, OpenOrbis, SDL2 (OpenGL ES 2.0), a decoupled 3-thread FFmpeg player with a zero-`sws_scale` YUV420P fast path, an in-process HTTPS `LocalHttpBridge` (Direct POSIX + mbedTLS), Romanian `.vtt`/`.srt` UTF-8/Windows-1250 subtitles, and full DualShock 4 navigation. Erotic / 18+ content is strictly excluded on PS4.

---

## Identitate pachet `.pkg`

| Câmp | Valoare |
|---|---|
| **Nume aplicație** | `ZonaFilme PS4` |
| **TITLE_ID** | `ZNFL00001` *(instalabil simultan cu `SLTV00001`)* |
| **CONTENT_ID** | `IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW` |
| **Versiune** | `01.00` (`v1.0.0`) |
| **Rezoluție UI** | `1920×1080` (OpenGL ES 2.0 hardware accelerated) |
| **Date locale PS4** | `/data/zonafilme/` (`favorites.json`, `history.json`, `settings.json`, `cache/`, `boot.log`) |

---

## Funcționalități cheie

- **Interfață 1080p fluidă (60 FPS):** gradiente texturate GPU dintr-un singur draw call, cache pentru text/măsurare/împărțire pe linii (`FreeType`) și grile filtrate cache-uite.
- **Player video FFmpeg decuplat pe 3 thread-uri:** demux + audio + video cu cozi `AVPacket`, fast path `YUV420P` fără `sws_scale` (`<= 1080p`), skip adaptiv la cadrele întârziate și swap `O(1)` al bufferelor YUV pentru upload GPU.
- **HTTPS nativ pe PS4:** `DirectHttpEngine` (POSIX sockets + mbedTLS) + `LocalHttpBridge` în proces pentru fluxuri HLS `.m3u8` / MP4 HTTPS, cu fallback automat pe `zonafilme.com/api/hls-proxy` și suport pentru linkuri multi-mirror separate prin `|`.
- **Postere rapide & cache pe disc:** proxy `zonafilme.com/api/hls-proxy` prioritar pentru `image.tmdb.org`, conversie `ARGB8888`, downscale bilinear pe thread secundar (`<= 480×480`), pauză automată în timpul redării video și salvare persistentă în `/data/zonafilme/cache/`.
- **Subtitrări românești:** suport `.vtt` și `.srt` cu detecție automată UTF-8 / Windows-1250, sincronizare live (`±0.5s`) și mărime reglabilă (Mic / Mediu / Mare).
- **Conținut potrivit pentru consolă:** toate filmele, serialele, rezultatele de căutare și genurile `erotic` / `adult` / `18+` / `xxx` sunt excluse automat în clientul PS4.
- **Control complet DualShock 4:** `D-Pad`/`Left Stick`, `X` Select/Play-Pauză, `O` Înapoi/OSD, `□` Favorite / Direct↔Proxy, `△` Reîncărcare / Subtitrări, `L1/R1` Gen / `±15s`, `L2/R2` Pagină / `±60s`, `Options` Detalii stream.

---

## Actualizări live vs `.pkg`

- **Se actualizează AUTOMAT (fără reinstalare):** catalogul de filme și seriale, episoadele noi, subtitrările, căutarea și posterele — toate vin live din `https://zonafilme.com/api/*`.
- **Necesită reinstalare `.pkg`:** modificările în codul C++ compilat (`eboot.bin`). *(Limitare a sistemului PlayStation 4.)*

---

## Instalare pe PS4 (GoldHEN)

1. Descarcă **`ZonaFilme-PS4.pkg`** din secțiunea [**Releases**](https://github.com/blgtsc1/zonafilme-ps4/releases).
2. Copiază fișierul în rădăcina unui stick USB formatat **exFAT**.
3. Pe PS4 cu **GoldHEN** activ: **Settings → GoldHEN → Package Installer** → selectează `ZonaFilme-PS4.pkg` și apasă **X**.

---

## Compilare din sursă

### Windows (PowerShell + OpenOrbis/PacBrew)
```powershell
powershell -ExecutionPolicy Bypass -File .\build-ps4.ps1 -Clean
```
*(Detectează automat toolchain-ul în `.\.toolchain` sau `D:\ps4\ps4\.toolchain`.)*

### Linux / Docker
```bash
export OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain
make pkg
```

Vezi și [`README-PS4.md`](README-PS4.md) pentru tabelul complet al comenzilor DualShock 4 și detalii de compilare.

---

## Linkuri

- **Website live:** [https://zonafilme.com](https://zonafilme.com)
- **Aplicația web ZonaFilme:** [github.com/blgtsc1/zonafilme](https://github.com/blgtsc1/zonafilme)
- **Releases PS4 `.pkg`:** [github.com/blgtsc1/zonafilme-ps4/releases](https://github.com/blgtsc1/zonafilme-ps4/releases)
- **Licență:** [MIT](LICENSE)
