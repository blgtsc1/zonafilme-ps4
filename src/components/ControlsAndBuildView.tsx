import { Gamepad2, HardDrive, Terminal } from 'lucide-react';

const MENU_CONTROLS = [
  { btn: 'D-Pad / Left Stick', action: 'Navigare direcțională fluidă cu auto-repeat (340ms / 115ms)' },
  { btn: 'Cross (X)', action: 'Selectare / Deschide detalii film sau serial / Redă' },
  { btn: 'Circle (O)', action: 'Înapoi la ecranul anterior / Deschide sidebar-ul din stânga' },
  { btn: 'Square (□)', action: 'Adaugă sau elimină din Favorite (/data/zonafilme/favorites.json)' },
  { btn: 'Triangle (△)', action: 'Reîncarcă catalogul live de pe zonafilme.com' },
  { btn: 'L1 / R1', action: 'Schimbă filtrul de gen sau sezonul serialului' },
  { btn: 'L2 / R2', action: 'Salt rapid cu o pagină în sus / jos în grila de postere' },
];

const PLAYER_CONTROLS = [
  { btn: 'Cross (X)', action: 'Play / Pauză + afișare OSD 4 secunde' },
  { btn: 'Circle (O)', action: 'Ascunde OSD (dacă este vizibil) sau ieșire înapoi la detalii' },
  { btn: 'L1 / R1', action: 'Derulare rapidă -15s / +15s' },
  { btn: 'L2 / R2', action: 'Derulare lungă -60s / +60s' },
  { btn: 'D-Pad Stânga / Dreapta', action: 'Sincronizare subtitrare -0.5s / +0.5s (OSD deschis) sau derulare ±10s' },
  { btn: 'Triangle (△)', action: 'Ciclare subtitrări românești: Mic → Mediu → Mare → Oprit' },
  { btn: 'Square (□)', action: 'Comutare live Direct ↔ Proxy HLS zonafilme.com cu păstrarea poziției' },
  { btn: 'Options', action: 'Afișează / ascunde OSD + panou informații stream (codec, rezoluție, replici)' },
];

export function ControlsView() {
  return (
    <div className="mx-auto w-full max-w-[1440px] space-y-6">
      <div>
        <h1 className="font-display text-xl font-semibold text-[#F5F5F7]">
          Control DualShock 4
        </h1>
        <p className="mt-0.5 text-sm text-[#A1A1AA]">
          Mapare nativă prin ScePad și SDL_GameController pentru navigare TV și redare video fullscreen
        </p>
      </div>

      <div className="grid grid-cols-1 gap-6 lg:grid-cols-2">
        <section className="rounded-lg border border-[#262630] bg-[#16161C] p-6">
          <div className="mb-4 flex items-center gap-2.5">
            <Gamepad2 className="h-5 w-5 text-[#E50914]" />
            <h2 className="font-display text-base font-semibold text-[#F5F5F7]">Meniuri & Catalog</h2>
          </div>
          <div className="divide-y divide-[#262630]">
            {MENU_CONTROLS.map((row) => (
              <div key={row.btn} className="flex items-start justify-between gap-4 py-3 text-sm">
                <span className="font-mono text-xs font-semibold text-[#F5C518] whitespace-nowrap">
                  {row.btn}
                </span>
                <span className="text-right text-xs text-[#D4D4D8]">{row.action}</span>
              </div>
            ))}
          </div>
        </section>

        <section className="rounded-lg border border-[#262630] bg-[#16161C] p-6">
          <div className="mb-4 flex items-center gap-2.5">
            <Gamepad2 className="h-5 w-5 text-[#E50914]" />
            <h2 className="font-display text-base font-semibold text-[#F5F5F7]">Player Video FFmpeg</h2>
          </div>
          <div className="divide-y divide-[#262630]">
            {PLAYER_CONTROLS.map((row) => (
              <div key={row.btn} className="flex items-start justify-between gap-4 py-3 text-sm">
                <span className="font-mono text-xs font-semibold text-[#F5C518] whitespace-nowrap">
                  {row.btn}
                </span>
                <span className="text-right text-xs text-[#D4D4D8]">{row.action}</span>
              </div>
            ))}
          </div>
        </section>
      </div>
    </div>
  );
}

export function BuildGuideView() {
  return (
    <div className="mx-auto w-full max-w-[1440px] space-y-6">
      <div>
        <h1 className="font-display text-xl font-semibold text-[#F5F5F7]">
          Compilare .PKG & Instalare PS4 GoldHEN
        </h1>
        <p className="mt-0.5 text-sm text-[#A1A1AA]">
          Identitate pachet: ZNFL00001 · IV0000-ZNFL00001_00-ZONAFILMEPS4HBRW · v01.00 · --paid 0x3800000000000035
        </p>
      </div>

      <div className="grid grid-cols-1 gap-6 lg:grid-cols-2">
        <section className="rounded-lg border border-[#262630] bg-[#16161C] p-6">
          <div className="mb-4 flex items-center gap-2.5">
            <Terminal className="h-5 w-5 text-[#E50914]" />
            <h2 className="font-display text-base font-semibold text-[#F5F5F7]">
              1. Compilare Windows (PowerShell)
            </h2>
          </div>
          <p className="mb-3 text-xs leading-relaxed text-[#A1A1AA]">
            Scriptul <span className="font-mono text-[#F5F5F7]">build-ps4.ps1</span> detectează automat{' '}
            <span className="font-mono text-[#F5F5F7]">.\.toolchain</span>,{' '}
            <span className="font-mono text-[#F5F5F7]">D:\ps4\ps4\.toolchain</span> sau{' '}
            <span className="font-mono text-[#F5F5F7]">$env:OO_PS4_TOOLCHAIN</span>, generează{' '}
            <span className="font-mono text-[#F5F5F7]">icon0.png</span>,{' '}
            <span className="font-mono text-[#F5F5F7]">pic0.png</span> și{' '}
            <span className="font-mono text-[#F5F5F7]">param.sfo</span>, apoi construiește pachetul final.
          </p>
          <pre className="overflow-x-auto rounded border border-[#262630] bg-[#0A0A0D] p-4 font-mono text-xs text-[#E4E4E7]">
{`pip install Pillow
.\\build-ps4.ps1
# Rezultat: ZonaFilme-PS4.pkg`}
          </pre>

          <div className="mb-3 mt-6 flex items-center gap-2.5">
            <Terminal className="h-5 w-5 text-[#E50914]" />
            <h2 className="font-display text-base font-semibold text-[#F5F5F7]">
              2. Compilare Linux / Docker
            </h2>
          </div>
          <pre className="overflow-x-auto rounded border border-[#262630] bg-[#0A0A0D] p-4 font-mono text-xs text-[#E4E4E7]">
{`export OO_PS4_TOOLCHAIN=/opt/OpenOrbis/PS4Toolchain
make pkg`}
          </pre>
        </section>

        <section className="rounded-lg border border-[#262630] bg-[#16161C] p-6">
          <div className="mb-4 flex items-center gap-2.5">
            <HardDrive className="h-5 w-5 text-[#E50914]" />
            <h2 className="font-display text-base font-semibold text-[#F5F5F7]">
              3. Instalare prin USB exFAT pe PS4 GoldHEN
            </h2>
          </div>
          <ol className="space-y-3 text-xs leading-relaxed text-[#D4D4D8]">
            <li>
              <span className="font-semibold text-[#F5F5F7]">1. Pregătire USB:</span> Formatează stick-ul USB în{' '}
              <span className="font-mono text-[#F5C518]">exFAT</span> și copiază{' '}
              <span className="font-mono text-[#F5F5F7]">ZonaFilme-PS4.pkg</span> în rădăcină.
            </li>
            <li>
              <span className="font-semibold text-[#F5F5F7]">2. GoldHEN Package Installer:</span> Conectează USB-ul la
              PS4 cu GoldHEN activ și deschide{' '}
              <span className="text-[#F5F5F7]">GoldHEN → Package Installer</span> (sau{' '}
              <span className="text-[#F5F5F7]">Debug Settings → Game → Package Installer</span>).
            </li>
            <li>
              <span className="font-semibold text-[#F5F5F7]">3. Instalare simultană:</span> Datorită{' '}
              <span className="font-mono text-[#F5C518]">TITLE_ID = ZNFL00001</span>, pachetul nu intră în conflict cu
              alte aplicații homebrew precum <span className="font-mono">SLTV00001</span>.
            </li>
            <li>
              <span className="font-semibold text-[#F5F5F7]">4. Date persistente:</span> Favoritele, istoricul,
              setările și cache-ul de postere se salvează automat în{' '}
              <span className="font-mono text-[#F5F5F7]">/data/zonafilme/</span>.
            </li>
          </ol>

          <div className="mt-6 border-t border-[#262630] pt-4 text-xs text-[#A1A1AA]">
            <div className="font-semibold text-[#F5F5F7]">Biblioteci linkate din PacBrew / OpenOrbis:</div>
            <p className="mt-1 font-mono text-[11px] leading-relaxed text-[#A1A1AA]">
              SDL2 · SDL2_ttf · SDL2_image · freetype · libpng · libjpeg · libwebp · ScePigletv2VSH · libavformat ·
              libavcodec · libswscale · libswresample · libavutil · libsamplerate · SceAudioOut · libcurl · mbedtls ·
              zlib · SceNet · ScePad · SceUserService · SceSystemService · SceSysUtil · SceSysmodule · SceLibcInternal ·
              --wrap=clock_gettime
            </p>
          </div>
        </section>
      </div>
    </div>
  );
}
