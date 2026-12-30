/**
 * @license
 * SPDX-License-Identifier: Apache-2.0
 */

import { useState } from 'react';
import JSZip from 'jszip';
import { Download } from 'lucide-react';
import { PROJECT_FILES } from './projectFiles';
import { TvSimulator } from './components/TvSimulator';
import { CodeExplorer } from './components/CodeExplorer';
import { BuildGuideView, ControlsView } from './components/ControlsAndBuildView';

type MainView = 'simulator' | 'code' | 'controls' | 'build';

export default function App() {
  const [view, setView] = useState<MainView>('simulator');
  const [exporting, setExporting] = useState(false);

  const handleExportZip = async () => {
    setExporting(true);
    try {
      const zip = new JSZip();
      for (const file of PROJECT_FILES) {
        zip.file(file.path, file.content);
      }
      const blob = await zip.generateAsync({ type: 'blob' });
      const url = URL.createObjectURL(blob);
      const a = document.createElement('a');
      a.href = url;
      a.download = 'ZonaFilme-PS4-ZNFL00001.zip';
      document.body.appendChild(a);
      a.click();
      document.body.removeChild(a);
      URL.revokeObjectURL(url);
    } finally {
      setExporting(false);
    }
  };

  return (
    <div className="min-h-screen bg-[#0A0A0D] text-[#F5F5F7]">
      {/* 3-Zone Top Bar Contract */}
      <header className="sticky top-0 z-30 border-b border-[#262630] bg-[#0A0A0D]/95 backdrop-blur">
        <div className="mx-auto flex max-w-[1440px] items-center justify-between gap-8 px-6 py-4">
          <button
            type="button"
            onClick={() => setView('simulator')}
            className="font-display text-lg font-bold tracking-tight whitespace-nowrap shrink-0"
          >
            <span className="text-[#E50914]">Zona</span>
            <span className="text-[#F5F5F7]">Filme PS4</span>
          </button>

          <nav className="hidden items-center gap-6 text-sm font-medium md:flex">
            {(
              [
                ['simulator', 'Simulator 1080p'],
                ['code', 'Cod Sursă C++17'],
                ['controls', 'DualShock 4'],
                ['build', 'Compilare PKG'],
              ] as [MainView, string][]
            ).map(([id, label]) => (
              <button
                key={id}
                type="button"
                onClick={() => setView(id)}
                className={`whitespace-nowrap shrink-0 border-b-2 pb-0.5 transition-colors ${
                  view === id
                    ? 'border-[#E50914] text-[#F5F5F7]'
                    : 'border-transparent text-[#A1A1AA] hover:text-[#F5F5F7]'
                }`}
              >
                {label}
              </button>
            ))}
          </nav>

          <button
            type="button"
            onClick={handleExportZip}
            disabled={exporting}
            className="inline-flex items-center gap-2 rounded-md bg-[#E50914] px-4 py-2 text-xs font-semibold text-white transition-colors hover:bg-[#f6121d] disabled:opacity-60 whitespace-nowrap shrink-0"
          >
            <Download className="h-3.5 w-3.5" />
            {exporting ? 'Se generează ZIP...' : 'Descarcă Proiect (.ZIP)'}
          </button>
        </div>

        {/* Mobile navigation row */}
        <div className="flex items-center gap-4 overflow-x-auto border-t border-[#262630] px-6 py-2.5 text-xs font-medium md:hidden">
          {(
            [
              ['simulator', 'Simulator 1080p'],
              ['code', 'Cod C++17'],
              ['controls', 'DualShock 4'],
              ['build', 'Compilare PKG'],
            ] as [MainView, string][]
          ).map(([id, label]) => (
            <button
              key={id}
              type="button"
              onClick={() => setView(id)}
              className={`whitespace-nowrap shrink-0 ${
                view === id ? 'text-[#E50914]' : 'text-[#A1A1AA]'
              }`}
            >
              {label}
            </button>
          ))}
        </div>
      </header>

      <main className="px-6 py-6">
        {view === 'simulator' && <TvSimulator />}
        {view === 'code' && <CodeExplorer />}
        {view === 'controls' && <ControlsView />}
        {view === 'build' && <BuildGuideView />}
      </main>
    </div>
  );
}
